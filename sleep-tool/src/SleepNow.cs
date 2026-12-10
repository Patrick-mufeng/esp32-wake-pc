using System;
using System.Drawing;
using System.Globalization;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;
using System.Windows.Forms;

// 双击 → 弹选择窗：立即睡眠 / N 分钟后睡眠
//
// 为什么双击也要先弹窗：定时睡眠是常用功能，如果双击就立刻睡，
// 想定时的用户就没有入口了。代价是多一次点击，但避免了误触。
//
// 命令行（可直接建快捷方式，跳过选择窗）：
//   SleepNow.exe 5m          5 分钟后睡眠
//   SleepNow.exe 30s         30 秒后睡眠
//   SleepNow.exe 1h          1 小时后睡眠
//   SleepNow.exe 90          90 秒后睡眠（纯数字默认按秒）
//   SleepNow.exe --now       立即睡眠
//
// 其它参数：
//   --hibernate   改为休眠（写入硬盘，断电也不丢状态）
//   --force       忽略其它程序的挂起阻拦（有未保存文档时会丢数据，慎用）
//   --dry-run     只打印将要执行的动作，不真的睡
//   --test-fire   倒计时走完只弹提示不真睡（验证流程用）
//
// 设计取舍：
//   * 用 WinForms 而不是 WPF/Console，因为 csc.exe 直接能编译，无外部依赖。
//   * 定时用 System.Windows.Forms.Timer + 墙上时间比对，而不是 CountDown 递减。
//     后者在系统休眠/时钟调整后会漂移，前者不会。
//   * 倒计时窗口置顶且显示剩余时间，用户随时能"算了"。

internal static class SleepNow
{
    // 版本号。发 release 时同步改这里和 CHANGELOG.md。
    public const string Version = "1.0.0";

    [DllImport("powrprof.dll", SetLastError = true)]
    private static extern bool SetSuspendState(bool hibernate, bool forceCritical, bool disableWakeEvent);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int MessageBoxW(IntPtr hWnd, string text, string caption, uint type);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool AttachConsole(int processId);

    private const int ATTACH_PARENT_PROCESS = -1;
    private const uint MB_ICONERROR = 0x00000010;

    // 选择窗里提供的预设时长（分钟）。0 = 立即。
    private static readonly int[] Presets = { 5, 10, 15, 30, 60 };

    private static bool g_hibernate;
    private static bool g_force;
    // --test-fire：倒计时跑完不真睡，只弹提示。用于验证流程
    // （远程桌面下系统进不了 S3，靠这个也能确认倒计时逻辑正常）
    private static bool g_noSleepOnFire;

    private static int Main(string[] args)
    {
        bool dryRun = false;
        int delaySeconds = -1;   // -1 = 未指定，走选择窗；0 = 立即

        foreach (string raw in args)
        {
            string a = raw.Trim().ToLowerInvariant();
            switch (a)
            {
                case "--dry-run":
                case "/dry-run":
                    dryRun = true;
                    continue;
                case "--version":
                case "/version":
                case "-v":
                    AttachConsole(ATTACH_PARENT_PROCESS);
                    Console.WriteLine("SleepNow v" + Version);
                    return 0;
                case "--hibernate":
                case "/hibernate":
                    g_hibernate = true;
                    continue;
                case "--force":
                case "/force":
                    g_force = true;
                    continue;
                case "--now":
                case "/now":
                    delaySeconds = 0;
                    continue;
                case "--test-fire":
                case "/test-fire":
                    g_noSleepOnFire = true;
                    continue;
            }

            int sec;
            if (TryParseDuration(a, out sec))
                delaySeconds = sec;
            else if (a.Length > 0 && a[0] != '-' && a[0] != '/')
            {
                // 认不出来的参数：不要静默忽略，否则用户以为
                // "SleepNow 5min" 生效了，实际弹的是选择窗。
                MessageBoxW(IntPtr.Zero,
                    "无法识别的参数：" + raw + "\r\n\r\n" +
                    "时长写法：5m（分钟）、30s（秒）、1h（小时）、90（秒）\r\n" +
                    "其它：--now（立即）、--hibernate（休眠）、--force、--dry-run",
                    "SleepNow", MB_ICONERROR);
                return 2;
            }
        }

        if (dryRun)
        {
            AttachConsole(ATTACH_PARENT_PROCESS);
            Console.WriteLine("SleepNow: SetSuspendState(hibernate={0}, forceCritical={1}, disableWakeEvent=false)",
                g_hibernate, g_force);
            Console.WriteLine(g_hibernate ? "-> 将进入休眠 (S4)" : "-> 将进入睡眠 (S3)");
            if (delaySeconds > 0)
                Console.WriteLine("-> 将在 " + delaySeconds + " 秒后执行");
            return 0;
        }

        // WinForms 的这两句必须在创建任何窗口之前调用，而且整个进程
        // 只能调用一次。之前把它们分别写在 ShowChooser 和 RunCountdown
        // 里，从选择窗点预设按钮时第二次调用直接抛
        // InvalidOperationException: "在应用程序中创建第一个 IWin32Window
        // 对象之前，必须调用 SetCompatibleTextRenderingDefault"。
        // 现在统一在 Main 最开头调一次，两个窗体的创建函数里都不再调。
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);

        // 三种入口：
        //   带了时长参数（5m / 30s / 1h / 90） → 直接倒计时，跳过选择窗
        //   带了 --now                          → 立即睡
        //   什么都没带                          → 先弹选择窗，再按选择走
        //
        // 注意这里是串行的：选择窗关掉之后才开倒计时窗。
        // 不要在按钮回调里嵌套 Application.Run（能跑但容易出诡异状态）。
        if (delaySeconds > 0)
            return RunCountdown(delaySeconds);

        if (delaySeconds == 0)
            return SleepImmediately();

        int chosen = ShowChooser();
        if (chosen < 0)
            return 0;              // 用户取消
        if (chosen == 0)
            return SleepImmediately();

        return RunCountdown(chosen);
    }

    // 解析 "5m" / "30s" / "1h" / "90"
    private static bool TryParseDuration(string s, out int seconds)
    {
        seconds = 0;
        if (string.IsNullOrEmpty(s)) return false;

        Match m = Regex.Match(s, @"^(\d+)\s*([smh]?)$");
        if (!m.Success) return false;

        int n;
        if (!int.TryParse(m.Groups[1].Value, NumberStyles.None, CultureInfo.InvariantCulture, out n))
            return false;
        if (n <= 0) return false;

        switch (m.Groups[2].Value)
        {
            case "m": n *= 60; break;
            case "h": n *= 3600; break;
            case "s": break;
            default:
                // 纯数字：<= 600 当秒，否则当分钟（"30" = 30 秒，"15" = 15 秒，
                // 但要输入 "900" 多半是指 900 秒。这里保守按秒处理，
                // 用户想用分钟就写 5m，避免歧义。）
                break;
        }

        if (n > 24 * 3600) return false;   // 上限一天，防止误输入
        seconds = n;
        return true;
    }

    // ---------------------------------------------------------------- 选择窗
    // 只负责收集用户意图，不自己启动倒计时。返回：
    //   >= 0  倒计时秒数（0 = 立即）
    //   -1    用户取消
    // 这样 Main 可以按「选择窗 → 倒计时窗」的顺序串行执行，
    // 不需要嵌套消息循环（嵌套 Application.Run 能跑但不稳）。
    private static int ShowChooser()
    {
        // 注意：这里不能调 Application.EnableVisualStyles / SetCompatibleTextRenderingDefault。
        // 那两句已在 Main 开头调过，重复调用会抛异常（踩过）。

        int result = -1;   // -1 = 用户取消

        using (var f = new BorderlessForm())
        {
            f.Text = "SleepNow v" + SleepNow.Version;
            f.ClientSize = new Size(376, 452);
            f.TopMost = true;
            try { f.Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch { }

            // ---- 关闭按钮（右上角小叉）----
            var close = new RoundButton();
            close.Text = "✕";
            close.Font = Theme.F(9f);
            close.ForeColor = Theme.TextFaint;
            close.Size = new Size(30, 30);
            close.Location = new Point(f.ClientSize.Width - 38, 12);
            close.Radius = 15;
            close.Click += delegate { f.Close(); };
            f.Controls.Add(close);

            // ---- 标题 ----
            var title = new Label();
            title.Text = "什么时候睡？";
            title.Font = Theme.F(17f, FontStyle.Bold);
            title.ForeColor = Theme.Text;
            title.AutoSize = true;
            title.BackColor = Color.Transparent;
            title.Location = new Point(28, 24);
            f.Controls.Add(title);

            var subtitle = new Label();
            subtitle.Text = g_hibernate ? "进入休眠 · 写入硬盘，断电不丢状态" : "进入睡眠 · 随时可以唤醒";
            subtitle.Font = Theme.F(9f);
            subtitle.ForeColor = Theme.TextDim;
            subtitle.AutoSize = true;
            subtitle.BackColor = Color.Transparent;
            subtitle.Location = new Point(30, 58);
            f.Controls.Add(subtitle);

            // ---- 分隔线 ----
            var sep1 = new Panel();
            sep1.BackColor = Theme.Line;
            sep1.Location = new Point(28, 88);
            sep1.Size = new Size(320, 1);
            f.Controls.Add(sep1);

            // ---- 胶囊选择器 ----
            var lblPick = new Label();
            lblPick.Text = "等多久";
            lblPick.Font = Theme.F(8.5f);
            lblPick.ForeColor = Theme.TextFaint;
            lblPick.AutoSize = true;
            lblPick.BackColor = Color.Transparent;
            lblPick.Location = new Point(29, 104);
            f.Controls.Add(lblPick);

            var pills = new PillSelector();
            pills.Values = Presets;
            pills.SelectedIndex = 0;
            pills.Location = new Point(26, 126);
            pills.Size = new Size(324, 44);
            f.Controls.Add(pills);

            // ---- 自定义分钟 ----
            var lblCustom = new Label();
            lblCustom.Text = "或自定义";
            lblCustom.Font = Theme.F(8.5f);
            lblCustom.ForeColor = Theme.TextFaint;
            lblCustom.AutoSize = true;
            lblCustom.BackColor = Color.Transparent;
            lblCustom.Location = new Point(29, 184);
            f.Controls.Add(lblCustom);

            var num = new NumberStepper();
            num.Minimum = 1;
            num.Maximum = 1440;
            num.Value = 20;
            num.Location = new Point(28, 203);
            num.Size = new Size(120, 32);
            f.Controls.Add(num);

            var lblUnit = new Label();
            lblUnit.Text = "分钟";
            lblUnit.Font = Theme.F(9.5f);
            lblUnit.ForeColor = Theme.TextDim;
            lblUnit.AutoSize = true;
            lblUnit.BackColor = Color.Transparent;
            lblUnit.Location = new Point(156, 210);
            f.Controls.Add(lblUnit);

            // ---- 预览文字：告诉用户现在选的是什么 ----
            var preview = new Label();
            preview.Text = "";
            preview.Font = Theme.F(9f);
            preview.ForeColor = Theme.AccentLight;
            preview.AutoSize = false;
            preview.TextAlign = ContentAlignment.MiddleRight;
            preview.BackColor = Color.Transparent;
            preview.Location = new Point(198, 209);
            preview.Size = new Size(150, 22);
            f.Controls.Add(preview);

            Action refreshPreview = delegate
            {
                int mins = pills.SelectedValue > 0 ? pills.SelectedValue : num.Value;
                DateTime at = DateTime.Now.AddMinutes(mins);
                preview.Text = mins + " 分钟后 · " + at.ToString("HH:mm");
            };

            // 记录用户最后一次操作的是胶囊还是步进器。
            // 之前用 pills.Focused 判断，但自绘控件不参与焦点链，
            // Focused 永远是 false，导致总是取错值。
            bool lastWasStepper = false;
            pills.SelectedValueChanged += delegate { lastWasStepper = false; refreshPreview(); };
            num.ValueChanged += delegate { lastWasStepper = true; refreshPreview(); };
            refreshPreview();

            // ---- 分隔线 ----
            var sep2 = new Panel();
            sep2.BackColor = Theme.Line;
            sep2.Location = new Point(28, 252);
            sep2.Size = new Size(320, 1);
            f.Controls.Add(sep2);

            // ---- 主按钮：开始倒计时 ----
            var go = new RoundButton();
            go.Text = "开始倒计时";
            go.Primary = true;
            go.Font = Theme.F(10.5f, FontStyle.Bold);
            go.Location = new Point(28, 278);
            go.Size = new Size(320, 48);
            go.Radius = 12;
            go.Click += delegate
            {
                // 看用户最后动的是哪个控件：动过步进器就用自定义数字，
                // 否则用胶囊选中的值。
                int mins = lastWasStepper ? num.Value : pills.SelectedValue;
                if (mins <= 0) mins = num.Value;
                result = mins * 60;
                f.Close();
            };
            f.Controls.Add(go);

            // ---- 立即睡眠 ----
            var nowBtn = new RoundButton();
            nowBtn.Text = "立即睡眠";
            nowBtn.Font = Theme.F(9.5f);
            nowBtn.Location = new Point(28, 334);
            nowBtn.Size = new Size(320, 40);
            nowBtn.Radius = 10;
            nowBtn.Click += delegate { result = 0; f.Close(); };
            f.Controls.Add(nowBtn);

            // ---- 底部提示 ----
            var hint = new Label();
            hint.Text = "倒计时期间显示悬浮窗，随时可以取消";
            hint.Font = Theme.F(8f);
            hint.ForeColor = Theme.TextFaint;
            hint.AutoSize = false;
            hint.TextAlign = ContentAlignment.MiddleCenter;
            hint.BackColor = Color.Transparent;
            hint.Location = new Point(28, 388);
            hint.Size = new Size(320, 20);
            f.Controls.Add(hint);

            // Esc 关闭
            f.KeyPreview = true;
            f.KeyDown += delegate(object s, KeyEventArgs e)
            {
                if (e.KeyCode == Keys.Escape) f.Close();
            };

            f.AcceptButton = null;

            // 窗口出现时淡入，比硬切好看
            f.Opacity = 0;
            var fade = new Timer();
            fade.Interval = 15;
            fade.Tick += delegate
            {
                f.Opacity += 0.16;
                if (f.Opacity >= 1) { f.Opacity = 1; fade.Stop(); }
            };
            f.Shown += delegate { fade.Start(); };
            f.FormClosed += delegate { fade.Stop(); };

            Application.Run(f);
        }

        return result;
    }


    // ---------------------------------------------------------------- 倒计时窗
    // 用环形进度 + 大字时钟。置顶、可拖动、可取消。
    //
    // 时间基准是「目标时间戳」而不是递减计数器：系统时间被调整、
    // 或者从睡眠恢复之后不会漂移。Tick 只负责把差值画出来。
    private static int RunCountdown(int totalSeconds)
    {
        // 同 ShowChooser：不要在这里重复调 EnableVisualStyles /
        // SetCompatibleTextRenderingDefault（已在 Main 调过）。

        DateTime deadline = DateTime.Now.AddSeconds(totalSeconds);
        bool fired = false;

        using (var f = new BorderlessForm())
        {
            f.Text = "即将睡眠";
            f.ClientSize = new Size(316, 376);
            f.TopMost = true;
            try { f.Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch { }

            var close = new RoundButton();
            close.Text = "✕";
            close.Font = Theme.F(9f);
            close.ForeColor = Theme.TextFaint;
            close.Size = new Size(30, 30);
            close.Location = new Point(f.ClientSize.Width - 38, 12);
            close.Radius = 15;
            close.Click += delegate { f.Close(); };
            f.Controls.Add(close);

            var cap = new Label();
            cap.Text = g_hibernate ? "即将进入休眠" : "即将进入睡眠";
            cap.Font = Theme.F(10f);
            cap.ForeColor = Theme.TextDim;
            cap.AutoSize = false;
            cap.TextAlign = ContentAlignment.MiddleCenter;
            cap.BackColor = Color.Transparent;
            cap.Location = new Point(20, 20);
            cap.Size = new Size(f.ClientSize.Width - 60, 22);
            f.Controls.Add(cap);

            // ---- 环形进度 ----
            var ring = new RingGauge();
            ring.Caption = "后自动执行";
            ring.Location = new Point(28, 52);
            ring.Size = new Size(260, 260);
            f.Controls.Add(ring);

            var cancel = new RoundButton();
            cancel.Text = "取消";
            cancel.Font = Theme.F(9.5f);
            cancel.Location = new Point(28, 324);
            cancel.Size = new Size(260, 36);
            cancel.Radius = 10;
            cancel.Click += delegate { f.Close(); };
            f.Controls.Add(cancel);

            // 先画第一帧，避免开门瞬间显示 0:00
            ring.Progress = 0;
            ring.ClockText = totalSeconds >= 3600
                ? string.Format("{0}:{1:00}:{2:00}", totalSeconds / 3600,
                                (totalSeconds % 3600) / 60, totalSeconds % 60)
                : string.Format("{0}:{1:00}", totalSeconds / 60, totalSeconds % 60);

            var timer = new Timer();
            timer.Interval = 100;
            timer.Tick += delegate
            {
                double left = (deadline - DateTime.Now).TotalSeconds;
                if (left <= 0)
                {
                    timer.Stop();
                    fired = true;
                    f.Hide();
                    Application.ExitThread();
                    return;
                }
                int s = (int)Math.Ceiling(left);
                ring.ClockText = s >= 3600
                    ? string.Format("{0}:{1:00}:{2:00}", s / 3600, (s % 3600) / 60, s % 60)
                    : string.Format("{0}:{1:00}", s / 60, s % 60);

                ring.Progress = 1.0 - (left / Math.Max(1, totalSeconds));
            };
            timer.Start();

            f.KeyPreview = true;
            f.KeyDown += delegate(object s, KeyEventArgs e)
            {
                if (e.KeyCode == Keys.Escape) f.Close();
            };

            f.FormClosed += delegate { timer.Stop(); };

            // 淡入，避免硬切
            f.Opacity = 0;
            var fade = new Timer();
            fade.Interval = 15;
            fade.Tick += delegate
            {
                f.Opacity += 0.16;
                if (f.Opacity >= 1) { f.Opacity = 1; fade.Stop(); }
            };
            f.Shown += delegate { fade.Start(); };
            f.FormClosed += delegate { fade.Stop(); };

            Application.Run(f);
        }

        // 只有计时真的到点才睡。取消/关窗都不睡。
        if (!fired)
            return 0;

        if (g_noSleepOnFire)
        {
            MessageBoxW(IntPtr.Zero,
                "倒计时结束。\r\n\r\n" +
                "（--test-fire 模式：没有真正进入睡眠）\r\n" +
                "去掉这个参数就会真的睡。",
                "SleepNow 测试模式", 0x00000040);
            return 0;
        }

        return SleepImmediately();
    }

    // ---------------------------------------------------------------- 睡眠
    private static int SleepImmediately()
    {
        try
        {
            // disableWakeEvent 恒为 false：确保键鼠/ESP32 仍然能唤醒
            if (SetSuspendState(g_hibernate, g_force, false))
                return 0;

            int err = Marshal.GetLastWin32Error();
            MessageBoxW(IntPtr.Zero,
                "进入睡眠失败。\r\n\r\nWin32 错误码: " + err +
                "\r\n\r\n可能原因：\r\n" +
                "1. 有程序正在阻止系统挂起（可试 --force）\r\n" +
                "2. 电源方案不允许睡眠\r\n" +
                "3. 驱动拒绝了挂起请求\r\n\r\n" +
                "请运行 powercfg /a 检查系统支持的睡眠状态。",
                "SleepNow", MB_ICONERROR);
            return 1;
        }
        catch (Exception ex)
        {
            MessageBoxW(IntPtr.Zero, "进入睡眠失败：" + ex.Message, "SleepNow", MB_ICONERROR);
            return 1;
        }
    }
}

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
    [DllImport("powrprof.dll", SetLastError = true)]
    private static extern bool SetSuspendState(bool hibernate, bool forceCritical, bool disableWakeEvent);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int MessageBoxW(IntPtr hWnd, string text, string caption, uint type);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool AttachConsole(int processId);

    // 让标题栏也用深色，跟窗体配色统一（Win10 1809+ / Win11）
    [DllImport("dwmapi.dll")]
    private static extern int DwmSetWindowAttribute(IntPtr hwnd, int attr, ref int value, int size);

    private const int DWMWA_USE_IMMERSIVE_DARK_MODE = 20;
    private const int DWMWA_USE_IMMERSIVE_DARK_MODE_OLD = 19;
    private const int DWMWA_CAPTION_COLOR = 35;

    // 把窗体标题栏染成指定深色。旧系统不支持时静默跳过，不影响功能。
    private static void ApplyDarkTitleBar(Form f)
    {
        try
        {
            int on = 1;
            if (DwmSetWindowAttribute(f.Handle, DWMWA_USE_IMMERSIVE_DARK_MODE,
                                      ref on, sizeof(int)) != 0)
            {
                DwmSetWindowAttribute(f.Handle, DWMWA_USE_IMMERSIVE_DARK_MODE_OLD,
                                      ref on, sizeof(int));
            }
        }
        catch { }
    }

    private const int ATTACH_PARENT_PROCESS = -1;
    private const uint MB_ICONERROR = 0x00000010;
    private const uint MB_ICONQUESTION = 0x00000020;
    private const uint MB_YESNO = 0x00000004;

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

        int result = -1;

        using (var f = new Form())
        {
            f.Text = "SleepNow";
            f.FormBorderStyle = FormBorderStyle.FixedDialog;
            f.MaximizeBox = false;
            f.MinimizeBox = false;
            f.StartPosition = FormStartPosition.CenterScreen;
            f.ClientSize = new Size(330, 300);
            f.BackColor = Color.FromArgb(24, 27, 35);
            f.ForeColor = Color.FromArgb(232, 230, 227);
            f.Font = new Font("Microsoft YaHei UI", 9.5f);
            try { f.Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch { }

            var head = new Label();
            head.Text = "什么时候睡？";
            head.Font = new Font("Microsoft YaHei UI", 14f, FontStyle.Bold);
            head.AutoSize = true;
            head.Location = new Point(22, 18);
            f.Controls.Add(head);

            var sub = new Label();
            sub.Text = g_hibernate ? "将进入休眠 (S4)" : "将进入睡眠 (S3)";
            sub.ForeColor = Color.FromArgb(130, 140, 160);
            sub.AutoSize = true;
            sub.Location = new Point(24, 52);
            f.Controls.Add(sub);

            int y = 82;

            // 「N 分钟后」预设按钮，两列布局
            for (int i = 0; i < Presets.Length; i++)
            {
                int mins = Presets[i];
                var b = MakeButton(mins + " 分钟后", 24 + (i % 2) * 143, y + (i / 2) * 44, 136, 38);
                int captured = mins;
                b.Click += delegate
                {
                    result = captured * 60;
                    f.Close();
                };
                f.Controls.Add(b);
            }
            y += ((Presets.Length + 1) / 2) * 44;

            // 自定义分钟数
            var lblCustom = new Label();
            lblCustom.Text = "自定义";
            lblCustom.AutoSize = true;
            lblCustom.ForeColor = Color.FromArgb(130, 140, 160);
            lblCustom.Location = new Point(24, y + 6);
            f.Controls.Add(lblCustom);

            var num = new NumericUpDown();
            num.Minimum = 1;
            num.Maximum = 1440;
            num.Value = 20;
            num.Location = new Point(78, y + 3);
            num.Size = new Size(64, 26);
            num.BackColor = Color.FromArgb(35, 40, 52);
            num.ForeColor = Color.FromArgb(232, 230, 227);
            num.BorderStyle = BorderStyle.FixedSingle;
            f.Controls.Add(num);

            var lblUnit = new Label();
            lblUnit.Text = "分钟";
            lblUnit.AutoSize = true;
            lblUnit.Location = new Point(148, y + 6);
            f.Controls.Add(lblUnit);

            var go = MakeButton("开始", 196, y, 64, 30);
            go.Click += delegate
            {
                result = ((int)num.Value) * 60;
                f.Close();
            };
            f.Controls.Add(go);

            y += 46;

            // 立即睡眠
            var now = MakeButton("立即睡眠", 24, y, 146, 40, true);
            now.BackColor = Color.FromArgb(63, 104, 214);
            now.ForeColor = Color.White;
            now.Click += delegate
            {
                result = 0;   // 0 秒 = 立即
                f.Close();
            };
            f.Controls.Add(now);

            var cancel = MakeButton("取消", 178, y, 128, 40);
            cancel.Click += delegate { f.Close(); };
            f.Controls.Add(cancel);

            f.AcceptButton = now;
            f.CancelButton = MakeCancelProxy(cancel);
            f.HandleCreated += delegate { ApplyDarkTitleBar(f); };

            Application.Run(f);
        }

        return result;
    }

    // WinForms 里 CancelButton 必须是 IButtonControl，Button 本身就是，
    // 这里只是让语义清楚一点。
    private static Button MakeCancelProxy(Button b) { return b; }

    private static Button MakeButton(string text, int x, int y, int w, int h, bool bold = false)
    {
        var b = new Button();
        b.Text = text;
        b.Location = new Point(x, y);
        b.Size = new Size(w, h);
        b.FlatStyle = FlatStyle.Flat;
        b.FlatAppearance.BorderColor = Color.FromArgb(58, 66, 82);
        b.BackColor = Color.FromArgb(35, 40, 52);
        b.ForeColor = Color.FromArgb(232, 230, 227);
        if (bold) b.Font = new Font("Microsoft YaHei UI", 10f, FontStyle.Bold);
        b.Cursor = Cursors.Hand;
        return b;
    }

    // ---------------------------------------------------------------- 倒计时窗
    private static int RunCountdown(int totalSeconds)
    {
        // 同 ShowChooser：不要在这里重复调 EnableVisualStyles /
        // SetCompatibleTextRenderingDefault（已在 Main 调过）。
        // 从选择窗点击预设按钮会走到这里，那时窗口已存在，
        // 再调一次就抛 InvalidOperationException。

        DateTime deadline = DateTime.Now.AddSeconds(totalSeconds);

        using (var f = new Form())
        {
            f.Text = "即将睡眠";
            f.FormBorderStyle = FormBorderStyle.FixedToolWindow;
            f.MaximizeBox = false;
            f.MinimizeBox = false;
            f.TopMost = true;
            f.StartPosition = FormStartPosition.CenterScreen;
            f.ClientSize = new Size(300, 168);
            f.BackColor = Color.FromArgb(24, 27, 35);
            f.ForeColor = Color.FromArgb(232, 230, 227);
            f.Font = new Font("Microsoft YaHei UI", 9.5f);
            try { f.Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch { }

            var cap = new Label();
            cap.Text = g_hibernate ? "即将进入休眠" : "即将进入睡眠";
            cap.AutoSize = true;
            cap.ForeColor = Color.FromArgb(130, 140, 160);
            cap.Location = new Point(24, 16);
            f.Controls.Add(cap);

            var clock = new Label();
            clock.Text = "0:00";
            clock.Font = new Font("Consolas", 38f, FontStyle.Bold);
            clock.ForeColor = Color.FromArgb(120, 160, 255);
            clock.AutoSize = true;
            clock.Location = new Point(22, 40);
            f.Controls.Add(clock);

            var bar = new ProgressBar();
            bar.Minimum = 0;
            bar.Maximum = 1000;
            bar.Value = 0;
            bar.Location = new Point(26, 118);
            bar.Size = new Size(248, 6);
            bar.Style = ProgressBarStyle.Continuous;
            f.Controls.Add(bar);

            var cancel = MakeButton("取消", 100, 132, 100, 26);
            cancel.Click += delegate { f.Close(); };
            f.Controls.Add(cancel);
            f.CancelButton = cancel;

            var timer = new Timer();
            timer.Interval = 200;
            timer.Tick += delegate
            {
                double left = (deadline - DateTime.Now).TotalSeconds;
                if (left <= 0)
                {
                    timer.Stop();
                    g_fired = true;
                    f.Hide();
                    Application.ExitThread();
                    return;
                }
                int s = (int)Math.Ceiling(left);
                // 超过 1 小时才显示小时位，平时看着更清爽
                clock.Text = s >= 3600
                    ? string.Format("{0}:{1:00}:{2:00}", s / 3600, (s % 3600) / 60, s % 60)
                    : string.Format("{0}:{1:00}", s / 60, s % 60);

                double pct = 1.0 - (left / Math.Max(1, totalSeconds));
                int v = (int)(pct * 1000);
                if (v < bar.Minimum) v = bar.Minimum;
                if (v > bar.Maximum) v = bar.Maximum;
                bar.Value = v;
            };
            timer.Start();

            f.FormClosed += delegate { timer.Stop(); };
            // HandleCreated 比 Shown 早，标题栏还没绘制出来就改属性才生效
            f.HandleCreated += delegate { ApplyDarkTitleBar(f); };

            Application.Run(f);

            // 只有计时真的到点才睡。用户点取消/关窗口都是 "cancelled"。
            // 之前用 DateTime.Now < deadline 判断，在时钟被调整或系统
            // 休眠恢复后会误判，改成显式标志位。
            if (!g_fired)
                return 0;

            if (g_noSleepOnFire)
            {
                // --test-fire：倒计时走完只提示不真睡，用来验证整个流程
                MessageBoxW(IntPtr.Zero,
                    "倒计时结束。\r\n\r\n" +
                    "（--test-fire 模式：没有真正进入睡眠）\r\n" +
                    "去掉这个参数就会真的睡。",
                    "SleepNow 测试模式", 0x00000040);  // MB_ICONINFORMATION
                return 0;
            }

            return SleepImmediately();
        }
    }

    // 计时器是否真的到点（区别于用户取消）
    private static bool g_fired;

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

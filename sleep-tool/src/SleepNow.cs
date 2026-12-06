using System;
using System.Runtime.InteropServices;

// 双击 → 立即进入睡眠（等同于开始菜单电源按钮里的"睡眠"）
//
// 可选参数：
//   --dry-run     只打印将要执行的动作，不真的睡（用于验证）
//   --hibernate   改为休眠（写入硬盘，断电也不丢状态）
//   --force       忽略其它程序的挂起阻拦（有未保存文档时会丢数据，慎用）

internal static class SleepNow
{
    [DllImport("powrprof.dll", SetLastError = true)]
    private static extern bool SetSuspendState(bool hibernate, bool forceCritical, bool disableWakeEvent);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int MessageBoxW(IntPtr hWnd, string text, string caption, uint type);

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool AttachConsole(int processId);

    private const int ATTACH_PARENT_PROCESS = -1;
    private const uint MB_ICONERROR = 0x00000010;

    private static int Main(string[] args)
    {
        bool hibernate = false;
        bool force = false;
        bool dryRun = false;

        foreach (string raw in args)
        {
            switch (raw.Trim().ToLowerInvariant())
            {
                case "--dry-run":
                case "/dry-run":
                    dryRun = true;
                    break;
                case "--hibernate":
                case "/hibernate":
                    hibernate = true;
                    break;
                case "--force":
                case "/force":
                    force = true;
                    break;
            }
        }

        if (dryRun)
        {
            AttachConsole(ATTACH_PARENT_PROCESS);
            Console.WriteLine("SleepNow: SetSuspendState(hibernate={0}, forceCritical={1}, disableWakeEvent=false)",
                hibernate, force);
            Console.WriteLine(hibernate ? "-> 将进入休眠 (S4)" : "-> 将进入睡眠 (S3)");
            return 0;
        }

        try
        {
            // disableWakeEvent 恒为 false：确保键鼠/ESP32 仍然能唤醒
            if (SetSuspendState(hibernate, force, false))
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

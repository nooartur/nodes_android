using System.Runtime.InteropServices;
using System.Text;

namespace nodes_android;

internal static class HevTun2SocksBridge
{
    private const string Library = "libhev-socks5-tunnel.so";
    private static readonly object Sync = new();
    private static Task<int>? worker;

    public static bool IsRunning
    {
        get { lock (Sync) return worker is { IsCompleted: false }; }
    }

    public static async Task<NodeActionResult> StartAsync(string config, int tunFd)
    {
        Task<int> current;
        lock (Sync)
        {
            if (worker is { IsCompleted: false })
                return new NodeActionResult(false, "tun2socks already running");
            var bytes = Encoding.UTF8.GetBytes(config);
            worker = Task.Run(() => Run(bytes, tunFd));
            current = worker;
        }

        var first = await Task.WhenAny(current, Task.Delay(250));
        if (first == current)
        {
            var code = await current;
            lock (Sync) if (ReferenceEquals(worker, current)) worker = null;
            return new NodeActionResult(false, $"tun2socks stopped during startup ({code})");
        }
        return new NodeActionResult(true, "tun2socks running");
    }

    public static async Task StopAsync()
    {
        Task<int>? current;
        lock (Sync) current = worker;
        if (current is null) return;
        NativeQuit();
        try { await current.WaitAsync(TimeSpan.FromSeconds(5)); } catch { }
        lock (Sync) if (ReferenceEquals(worker, current)) worker = null;
    }

    public static (ulong TxPackets, ulong TxBytes, ulong RxPackets, ulong RxBytes) Stats()
    {
        if (!IsRunning) return default;
        NativeStats(out var txPackets, out var txBytes, out var rxPackets, out var rxBytes);
        return ((ulong)txPackets, (ulong)txBytes, (ulong)rxPackets, (ulong)rxBytes);
    }

    private static int Run(byte[] config, int tunFd)
    {
        var pointer = Marshal.AllocHGlobal(config.Length);
        try
        {
            Marshal.Copy(config, 0, pointer, config.Length);
            return NativeMainFromString(pointer, (uint)config.Length, tunFd);
        }
        finally
        {
            Marshal.FreeHGlobal(pointer);
        }
    }

    [DllImport(Library, EntryPoint = "hev_socks5_tunnel_main_from_str", CallingConvention = CallingConvention.Cdecl)]
    private static extern int NativeMainFromString(IntPtr config, uint configLength, int tunFd);

    [DllImport(Library, EntryPoint = "hev_socks5_tunnel_quit", CallingConvention = CallingConvention.Cdecl)]
    private static extern void NativeQuit();

    [DllImport(Library, EntryPoint = "hev_socks5_tunnel_stats", CallingConvention = CallingConvention.Cdecl)]
    private static extern void NativeStats(out nuint txPackets, out nuint txBytes, out nuint rxPackets, out nuint rxBytes);
}

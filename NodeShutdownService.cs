namespace nodes_android;

internal static class NodeShutdownService
{
    private static readonly SemaphoreSlim Gate = new(1, 1);
    private static bool completed;

    public static bool IsCompleted => Volatile.Read(ref completed);

    public static async Task ShutdownAsync(CancellationToken cancellationToken = default)
    {
        await Gate.WaitAsync(cancellationToken);
        try
        {
            if (completed) return;
            NodeState.AppendEvent("SHUTDOWN requested");

            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
            timeout.CancelAfter(TimeSpan.FromSeconds(8));
            try
            {
                await AndroidNodeTransport.StopAsync(timeout.Token);
            }
            catch (OperationCanceledException)
            {
                NodeState.AppendEvent("SHUTDOWN timeout");
            }
            finally
            {
                // Idempotent final sweep for partially started services.
                try { await RelayTrafficService.StopSocksAsync(); } catch { }
                try { await SeedService.StopHttpAsync(preserveEnabledSetting: true); } catch { }
                LanDiscoveryService.Stop();
            }

            NodeState.AppendEvent("SHUTDOWN complete");
            Volatile.Write(ref completed, true);
        }
        finally
        {
            Gate.Release();
        }
    }

    internal static void ResetAfterStart() => Volatile.Write(ref completed, false);
}

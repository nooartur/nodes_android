using System.Collections.ObjectModel;

#if ANDROID
using Android.App;
using Android.Bluetooth;
using Android.Content;
using Android.OS;
using AndroidX.Core.Content;
#endif

namespace nodes_android;

internal sealed record BluetoothInviteDevice(string Name, string Address, string BondState)
{
    public override string ToString() => $"{Name} {Address} ({BondState})";
}

internal sealed record BluetoothInviteProgress(int Done, int Total, int Requested, int AlreadyPaired, int Failed, string Device);

internal static class BluetoothInviteService
{
    public static ObservableCollection<BluetoothInviteDevice> Devices { get; } = new();

#if ANDROID
    private static BluetoothDiscoveryReceiver? receiver;
    private static TaskCompletionSource<bool>? discoveryFinished;

    public static async Task<string> ScanAsync(CancellationToken cancellationToken = default)
    {
        await EnsurePermissionsAsync();
        var adapter = BluetoothAdapter.DefaultAdapter;
        if (adapter is null) return "Bluetooth adapter is unavailable";
        if (!adapter.IsEnabled) return "Bluetooth is disabled";

        Devices.Clear();
        AddBondedDevices(adapter);

        receiver?.Dispose();
        discoveryFinished = new TaskCompletionSource<bool>();
        receiver = new BluetoothDiscoveryReceiver();
        var context = Android.App.Application.Context;
        context.RegisterReceiver(receiver, new IntentFilter(BluetoothDevice.ActionFound));
        context.RegisterReceiver(receiver, new IntentFilter(BluetoothAdapter.ActionDiscoveryFinished));

        if (adapter.IsDiscovering)
        {
            adapter.CancelDiscovery();
        }

        if (!adapter.StartDiscovery())
        {
            SafeUnregister();
            return "Bluetooth discovery did not start";
        }

        using var cancel = cancellationToken.Register(() =>
        {
            try { adapter.CancelDiscovery(); } catch { }
            discoveryFinished?.TrySetCanceled(cancellationToken);
        });

        try
        {
            await discoveryFinished.Task.WaitAsync(TimeSpan.FromSeconds(18), cancellationToken);
        }
        catch (TimeoutException)
        {
            try { adapter.CancelDiscovery(); } catch { }
        }
        finally
        {
            SafeUnregister();
        }

        return Devices.Count == 0 ? "No Bluetooth devices found" : $"Found {Devices.Count} Bluetooth devices";
    }

    public static async Task<string> MakeDiscoverableAsync()
    {
        await EnsurePermissionsAsync();
        var adapter = BluetoothAdapter.DefaultAdapter;
        if (adapter is null) return "Bluetooth adapter is unavailable";
        if (!adapter.IsEnabled) return "Bluetooth is disabled";

        var intent = new Intent(BluetoothAdapter.ActionRequestDiscoverable);
        intent.PutExtra(BluetoothAdapter.ExtraDiscoverableDuration, 300);
        intent.AddFlags(ActivityFlags.NewTask);
        Android.App.Application.Context.StartActivity(intent);
        return "Discovery request opened. Use Bluetooth device name: noods";
    }

    public static async Task<string> PairAsync(BluetoothInviteDevice item)
    {
        await EnsurePermissionsAsync();
        return PairCore(item);
    }

    public static async Task<string> InviteAllAsync(
        IProgress<BluetoothInviteProgress>? progress = null,
        CancellationToken cancellationToken = default)
    {
        await EnsurePermissionsAsync();
        var snapshot = Devices.ToList();
        if (snapshot.Count == 0) return "No Bluetooth devices to invite. Scan first.";

        var requested = 0;
        var alreadyPaired = 0;
        var failed = 0;
        for (var index = 0; index < snapshot.Count; ++index)
        {
            cancellationToken.ThrowIfCancellationRequested();
            var item = snapshot[index];
            var result = PairCore(item);
            if (result.StartsWith("Already", StringComparison.OrdinalIgnoreCase))
            {
                ++alreadyPaired;
            }
            else if (result.StartsWith("Pairing request sent", StringComparison.OrdinalIgnoreCase))
            {
                ++requested;
            }
            else
            {
                ++failed;
            }

            progress?.Report(new BluetoothInviteProgress(index + 1, snapshot.Count, requested, alreadyPaired, failed, item.ToString()));
            await Task.Delay(TimeSpan.FromSeconds(2), cancellationToken);
        }

        return $"Invite all done. requested={requested}, already paired={alreadyPaired}, failed={failed}";
    }

    private static string PairCore(BluetoothInviteDevice item)
    {
        var adapter = BluetoothAdapter.DefaultAdapter;
        if (adapter is null) return "Bluetooth adapter is unavailable";
        var device = adapter.GetRemoteDevice(item.Address);
        if (device is null) return "Bluetooth device is unavailable";
        if (device.BondState == Bond.Bonded) return "Already paired";

        return device.CreateBond()
            ? "Pairing request sent. Ask the other person to approve it."
            : "Pairing request was not accepted by Android";
    }

    public static async Task<string> SendSeedAsync()
    {
        await EnsurePermissionsAsync();
        var state = NodeState.LoadOrCreate();
        var seed = await SeedService.EnableHttpAsync(state.NodeId, AndroidNodeTransport.ListenPort);
        if (!seed.Success) return seed.Message;
        if (!File.Exists(SeedService.SeedFilePath)) return "seed.html is missing";

        var context = Android.App.Application.Context;
        var file = new Java.IO.File(SeedService.SeedFilePath);
        var uri = AndroidX.Core.Content.FileProvider.GetUriForFile(context, context.PackageName + ".fileprovider", file);

        var bluetooth = BuildSeedSendIntent(uri);
        bluetooth.SetPackage("com.android.bluetooth");
        try
        {
            context.StartActivity(bluetooth);
            return "Bluetooth transfer opened with seed.html attached.";
        }
        catch (ActivityNotFoundException)
        {
            var chooser = Intent.CreateChooser(BuildSeedSendIntent(uri), "Send seed.html");
            chooser?.AddFlags(ActivityFlags.NewTask);
            context.StartActivity(chooser);
            return "Bluetooth app was not found. Android share opened with seed.html attached.";
        }
    }

    private static void AddBondedDevices(BluetoothAdapter adapter)
    {
        foreach (var device in adapter.BondedDevices ?? Array.Empty<BluetoothDevice>())
        {
            AddOrUpdate(device);
        }
    }

    private static Intent BuildSeedSendIntent(Android.Net.Uri uri)
    {
        var send = new Intent(Intent.ActionSend);
        send.SetType("text/html");
        send.PutExtra(Intent.ExtraSubject, "2P2 seed.html from noods");
        send.PutExtra(Intent.ExtraText, "2P2 seed.html");
        send.PutExtra(Intent.ExtraStream, uri);
        send.ClipData = ClipData.NewUri(Android.App.Application.Context.ContentResolver, "seed.html", uri);
        send.AddFlags(ActivityFlags.NewTask | ActivityFlags.GrantReadUriPermission);
        return send;
    }

    private static void AddOrUpdate(BluetoothDevice device)
    {
        var address = device.Address ?? string.Empty;
        if (address.Length == 0) return;
        var existing = Devices.FirstOrDefault(item => item.Address == address);
        var name = string.IsNullOrWhiteSpace(device.Name) ? "unknown" : device.Name;
        var item = new BluetoothInviteDevice(name, address, device.BondState.ToString());
        MainThread.BeginInvokeOnMainThread(() =>
        {
            var index = existing is null ? -1 : Devices.IndexOf(existing);
            if (index >= 0) Devices[index] = item;
            else Devices.Add(item);
        });
    }

    private static void SafeUnregister()
    {
        if (receiver is null) return;
        try { Android.App.Application.Context.UnregisterReceiver(receiver); } catch { }
        receiver.Dispose();
        receiver = null;
    }

    private static async Task EnsurePermissionsAsync()
    {
        await Permissions.RequestAsync<BluetoothRuntimePermission>();
    }

    private sealed class BluetoothRuntimePermission : Permissions.BasePlatformPermission
    {
        public override (string androidPermission, bool isRuntime)[] RequiredPermissions => OperatingSystem.IsAndroidVersionAtLeast(31)
            ? new[]
            {
                (Android.Manifest.Permission.BluetoothScan, true),
                (Android.Manifest.Permission.BluetoothConnect, true)
            }
            : new[]
            {
                (Android.Manifest.Permission.AccessFineLocation, true)
            };
    }

    private sealed class BluetoothDiscoveryReceiver : BroadcastReceiver
    {
        public override void OnReceive(Context? context, Intent? intent)
        {
            if (intent?.Action == BluetoothDevice.ActionFound)
            {
                var device = OperatingSystem.IsAndroidVersionAtLeast(33)
                    ? intent.GetParcelableExtra(BluetoothDevice.ExtraDevice, Java.Lang.Class.FromType(typeof(BluetoothDevice))) as BluetoothDevice
                    : intent.GetParcelableExtra(BluetoothDevice.ExtraDevice) as BluetoothDevice;
                if (device is not null) AddOrUpdate(device);
            }
            else if (intent?.Action == BluetoothAdapter.ActionDiscoveryFinished)
            {
                discoveryFinished?.TrySetResult(true);
            }
        }
    }
#else
    public static Task<string> ScanAsync(CancellationToken cancellationToken = default) =>
        Task.FromResult("Bluetooth invite is available on Android");

    public static Task<string> MakeDiscoverableAsync() =>
        Task.FromResult("Bluetooth invite is available on Android");

    public static Task<string> PairAsync(BluetoothInviteDevice item) =>
        Task.FromResult("Bluetooth invite is available on Android");

    public static Task<string> InviteAllAsync(
        IProgress<BluetoothInviteProgress>? progress = null,
        CancellationToken cancellationToken = default) =>
        Task.FromResult("Bluetooth invite is available on Android");

    public static Task<string> SendSeedAsync() =>
        Task.FromResult("Bluetooth invite is available on Android");
#endif
}

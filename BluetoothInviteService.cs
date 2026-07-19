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

internal static class BluetoothInviteService
{
    public static ObservableCollection<BluetoothInviteDevice> Devices { get; } = new();

#if ANDROID
    private static BluetoothDiscoveryReceiver? receiver;
    private static TaskCompletionSource<bool>? discoveryFinished;
    private static BluetoothBondReceiver? bondReceiver;
    private static TaskCompletionSource<Bond>? bondFinished;
    private static string bondAddress = string.Empty;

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
        var filter = new IntentFilter(BluetoothDevice.ActionFound);
        filter.AddAction(BluetoothAdapter.ActionDiscoveryFinished);
        ContextCompat.RegisterReceiver(context, receiver, filter, ContextCompat.ReceiverExported);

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
            await discoveryFinished.Task.WaitAsync(TimeSpan.FromSeconds(30), cancellationToken);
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
        return await PairCoreAsync(item);
    }

    private static async Task<string> PairCoreAsync(BluetoothInviteDevice item)
    {
        var adapter = BluetoothAdapter.DefaultAdapter;
        if (adapter is null) return "Bluetooth adapter is unavailable";
        var device = adapter.GetRemoteDevice(item.Address);
        if (device is null) return "Bluetooth device is unavailable";
        if (device.BondState == Bond.Bonded) return "Already paired";

        SafeUnregisterBond();
        bondAddress = item.Address;
        bondFinished = new TaskCompletionSource<Bond>();
        bondReceiver = new BluetoothBondReceiver();
        ContextCompat.RegisterReceiver(
            Android.App.Application.Context,
            bondReceiver,
            new IntentFilter(BluetoothDevice.ActionBondStateChanged),
            ContextCompat.ReceiverExported);

        if (!device.CreateBond())
        {
            SafeUnregisterBond();
            return "Pairing request was not accepted by Android";
        }

        try
        {
            var state = await bondFinished.Task.WaitAsync(TimeSpan.FromSeconds(45));
            return state == Bond.Bonded
                ? "Paired"
                : "Pairing failed or was cancelled";
        }
        catch (TimeoutException)
        {
            return "Pairing request sent; waiting for Android confirmation";
        }
        finally
        {
            SafeUnregisterBond();
        }
    }

    public static async Task<string> SendSeedAsync(BluetoothInviteDevice? item = null)
    {
        await EnsurePermissionsAsync();
        if (item is not null && !IsBonded(item))
        {
            var paired = await PairCoreAsync(item);
            if (!IsBonded(item))
            {
                return paired;
            }
        }

        var state = NodeState.LoadOrCreate();
        var seed = await SeedService.EnableHttpAsync(state.NodeId, AndroidNodeTransport.ListenPort);
        if (!seed.Success) return seed.Message;
        if (!File.Exists(SeedService.SeedFilePath)) return "seed.html is missing";

        var context = Android.App.Application.Context;
        var file = new Java.IO.File(SeedService.SeedFilePath);
        var uri = AndroidX.Core.Content.FileProvider.GetUriForFile(context, context.PackageName + ".fileprovider", file);

        var bluetooth = BuildSeedSendIntent(uri, item);
        bluetooth.SetPackage("com.android.bluetooth");
        try
        {
            GrantUriPermissionToBluetooth(context, uri);
            context.StartActivity(bluetooth);
            return item is null
                ? "Bluetooth transfer opened with seed.html attached."
                : $"Bluetooth transfer opened for {item.Name}.";
        }
        catch (ActivityNotFoundException)
        {
            var chooser = Intent.CreateChooser(BuildSeedSendIntent(uri, item), "Send seed.html");
            chooser?.AddFlags(ActivityFlags.NewTask);
            context.StartActivity(chooser);
            return "Bluetooth app was not found. Android share opened with seed.html attached.";
        }
    }

    public static bool IsBonded(BluetoothInviteDevice item)
    {
        var adapter = BluetoothAdapter.DefaultAdapter;
        var device = adapter?.GetRemoteDevice(item.Address);
        return device?.BondState == Bond.Bonded;
    }

    private static void AddBondedDevices(BluetoothAdapter adapter)
    {
        foreach (var device in adapter.BondedDevices ?? Array.Empty<BluetoothDevice>())
        {
            AddOrUpdate(device);
        }
    }

    private static Intent BuildSeedSendIntent(Android.Net.Uri uri, BluetoothInviteDevice? item)
    {
        var send = new Intent(Intent.ActionSend);
        send.SetType("application/octet-stream");
        send.PutExtra(Intent.ExtraSubject, "2P2 seed.html from noods");
        send.PutExtra(Intent.ExtraStream, uri);
        if (item is not null)
        {
            var device = BluetoothAdapter.DefaultAdapter?.GetRemoteDevice(item.Address);
            if (device is not null)
            {
                send.PutExtra(BluetoothDevice.ExtraDevice, device);
            }
        }
        send.ClipData = ClipData.NewUri(Android.App.Application.Context.ContentResolver, "seed.html", uri);
        send.AddFlags(ActivityFlags.NewTask | ActivityFlags.GrantReadUriPermission);
        return send;
    }

    private static void GrantUriPermissionToBluetooth(Context context, Android.Net.Uri uri)
    {
        try
        {
            context.GrantUriPermission("com.android.bluetooth", uri, ActivityFlags.GrantReadUriPermission);
        }
        catch
        {
        }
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

    private static void SafeUnregisterBond()
    {
        if (bondReceiver is null) return;
        try { Android.App.Application.Context.UnregisterReceiver(bondReceiver); } catch { }
        bondReceiver.Dispose();
        bondReceiver = null;
        bondFinished = null;
        bondAddress = string.Empty;
    }

    private static async Task EnsurePermissionsAsync()
    {
        var status = await Permissions.RequestAsync<BluetoothRuntimePermission>();
        if (status != PermissionStatus.Granted)
        {
            throw new UnauthorizedAccessException("Bluetooth permission denied");
        }
    }

    private sealed class BluetoothRuntimePermission : Permissions.BasePlatformPermission
    {
        public override (string androidPermission, bool isRuntime)[] RequiredPermissions => OperatingSystem.IsAndroidVersionAtLeast(31)
            ? new[]
            {
                (Android.Manifest.Permission.BluetoothScan, true),
                (Android.Manifest.Permission.BluetoothConnect, true),
                (Android.Manifest.Permission.AccessFineLocation, true)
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

    private sealed class BluetoothBondReceiver : BroadcastReceiver
    {
        public override void OnReceive(Context? context, Intent? intent)
        {
            if (intent?.Action != BluetoothDevice.ActionBondStateChanged) return;
            var device = OperatingSystem.IsAndroidVersionAtLeast(33)
                ? intent.GetParcelableExtra(BluetoothDevice.ExtraDevice, Java.Lang.Class.FromType(typeof(BluetoothDevice))) as BluetoothDevice
                : intent.GetParcelableExtra(BluetoothDevice.ExtraDevice) as BluetoothDevice;
            if (device?.Address is null ||
                !string.Equals(device.Address, bondAddress, StringComparison.OrdinalIgnoreCase)) {
                return;
            }

            AddOrUpdate(device);
            if (device.BondState is Bond.Bonded or Bond.None)
            {
                bondFinished?.TrySetResult(device.BondState);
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

    public static Task<string> SendSeedAsync(BluetoothInviteDevice? item = null) =>
        Task.FromResult("Bluetooth invite is available on Android");

    public static bool IsBonded(BluetoothInviteDevice item) => false;
#endif
}

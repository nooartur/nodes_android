using Android.App;
using Android.Content;
using Android.Content.PM;
using Android.OS;

namespace nodes_android
{
    [Activity(Theme = "@style/Maui.SplashTheme", MainLauncher = true, LaunchMode = LaunchMode.SingleTop,
        ConfigurationChanges = ConfigChanges.ScreenSize | ConfigChanges.Orientation | ConfigChanges.UiMode |
                               ConfigChanges.ScreenLayout | ConfigChanges.SmallestScreenSize | ConfigChanges.Density)]
    public class MainActivity : MauiAppCompatActivity
    {
        private const int VpnPermissionRequest = 2202;
        private TaskCompletionSource<bool>? vpnPermission;
        internal static MainActivity? Current { get; private set; }

        protected override void OnCreate(Bundle? savedInstanceState)
        {
            Current = this;
            base.OnCreate(savedInstanceState);
        }

        protected override void OnDestroy()
        {
            if (!NodeShutdownService.IsCompleted)
            {
                try { NodeShutdownService.ShutdownAsync().Wait(TimeSpan.FromSeconds(5)); }
                catch { }
            }
            if (ReferenceEquals(Current, this)) Current = null;
            vpnPermission?.TrySetResult(false);
            base.OnDestroy();
        }

        internal void ExitApplication()
        {
            FinishAndRemoveTask();
            Android.OS.Process.KillProcess(Android.OS.Process.MyPid());
        }

        internal Task<bool> RequestVpnPermissionAsync(Intent permissionIntent)
        {
            if (vpnPermission is not null) return vpnPermission.Task;
            vpnPermission = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
#pragma warning disable CS0618
            StartActivityForResult(permissionIntent, VpnPermissionRequest);
#pragma warning restore CS0618
            return vpnPermission.Task;
        }

        protected override void OnActivityResult(int requestCode, Result resultCode, Intent? data)
        {
            base.OnActivityResult(requestCode, resultCode, data);
            if (requestCode != VpnPermissionRequest) return;
            var completion = vpnPermission;
            vpnPermission = null;
            completion?.TrySetResult(resultCode == Result.Ok);
        }
    }
}

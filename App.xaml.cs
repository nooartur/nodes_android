using Microsoft.Extensions.DependencyInjection;

namespace nodes_android
{
    public partial class App : Application
    {
        public App()
        {
            InitializeComponent();
        }

        protected override Window CreateWindow(IActivationState? activationState)
        {
            if (LocalCredentialService.IsUnlocked)
                return new Window(new AppShell());

            var lockPage = new LocalCredentialPage();
            var window = new Window(lockPage);
            lockPage.Unlocked += (_, _) => window.Page = new AppShell();
            return window;
        }

        internal static void ShowLocalCredentialLock()
        {
            var window = Current?.Windows.FirstOrDefault();
            if (window is null) return;
            var lockPage = new LocalCredentialPage();
            lockPage.Unlocked += (_, _) => window.Page = new AppShell();
            window.Page = lockPage;
        }
    }
}

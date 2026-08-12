namespace nodes_android
{
    public partial class AppShell : Shell
    {
        public AppShell()
        {
            InitializeComponent();
            if (AppInfo.Current.PackageName.Equals(
                    "nodes_android.frolovchess",
                    StringComparison.OrdinalIgnoreCase))
            {
                // The public Chess APK goes straight to Arena. Noo Nodes
                // remains its background transport and has independent data.
                RootContent.Title = "Frolov Chess";
                RootContent.ContentTemplate = new DataTemplate(typeof(ChessPage));
            }
            Routing.RegisterRoute(nameof(MainPage), typeof(MainPage));
            Routing.RegisterRoute(nameof(ServicePage), typeof(ServicePage));
            Routing.RegisterRoute(nameof(SecurityPage), typeof(SecurityPage));
            Routing.RegisterRoute(nameof(ChatPage), typeof(ChatPage));
            Routing.RegisterRoute(nameof(MailPage), typeof(MailPage));
            Routing.RegisterRoute(nameof(ProgramsPage), typeof(ProgramsPage));
            Routing.RegisterRoute(nameof(FilesPage), typeof(FilesPage));
            Routing.RegisterRoute(nameof(RelayPage), typeof(RelayPage));
            Routing.RegisterRoute(nameof(LocalCredentialSettingsPage), typeof(LocalCredentialSettingsPage));
            Routing.RegisterRoute(nameof(BluetoothPage), typeof(BluetoothPage));
            Routing.RegisterRoute(nameof(LanBeaconPage), typeof(LanBeaconPage));
            Routing.RegisterRoute(nameof(NetworkRulesPage), typeof(NetworkRulesPage));
            Routing.RegisterRoute(nameof(PictureIdentityPage), typeof(PictureIdentityPage));
            Routing.RegisterRoute(nameof(ChessPage), typeof(ChessPage));
        }
    }
}

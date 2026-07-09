namespace nodes_android
{
    public partial class AppShell : Shell
    {
        public AppShell()
        {
            InitializeComponent();
            Routing.RegisterRoute(nameof(ServicePage), typeof(ServicePage));
            Routing.RegisterRoute(nameof(ChatPage), typeof(ChatPage));
            Routing.RegisterRoute(nameof(MailPage), typeof(MailPage));
            Routing.RegisterRoute(nameof(ProgramsPage), typeof(ProgramsPage));
            Routing.RegisterRoute(nameof(FilesPage), typeof(FilesPage));
            Routing.RegisterRoute(nameof(RelayPage), typeof(RelayPage));
            Routing.RegisterRoute(nameof(LocalCredentialSettingsPage), typeof(LocalCredentialSettingsPage));
            Routing.RegisterRoute(nameof(BluetoothBeaconPage), typeof(BluetoothBeaconPage));
            Routing.RegisterRoute(nameof(LanBeaconPage), typeof(LanBeaconPage));
        }
    }
}

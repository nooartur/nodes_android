namespace nodes_android;

public partial class MainPage : ContentPage
{
    private bool startupDiscoveryStarted;
    private bool pictureIdentityStarted;
    private readonly IDispatcherTimer refreshTimer;

    public MainPage()
    {
        InitializeComponent();
        RefreshNodeState();
        refreshTimer = Dispatcher.CreateTimer();
        refreshTimer.Interval = TimeSpan.FromSeconds(2);
        refreshTimer.Tick += (_, _) => RefreshNodeState();
        refreshTimer.Start();
    }

    protected override async void OnAppearing()
    {
        base.OnAppearing();
        RefreshNodeState();
        if (!pictureIdentityStarted)
        {
            pictureIdentityStarted = true;
            _ = RefreshPictureIdentityAsync();
        }
        else if (File.Exists(PictureIdentityService.OwnPreviewPath))
        {
            PictureIdentityButton.Source = PictureIdentityService.FreshSource(PictureIdentityService.OwnPreviewPath);
        }
        if (startupDiscoveryStarted)
        {
            return;
        }

        startupDiscoveryStarted = true;
        await RunBootstrapDiscoveryAsync();
    }

    private void RefreshNodeState()
    {
        try
        {
            var state = NodeState.LoadOrCreate();
            NodeIdButton.Text = state.NodeId;
            NodeStatusLabel.Text = AndroidNodeTransport.ListenPort == 0 ? "Starting" : "Running";
            PortLabel.Text = AndroidNodeTransport.ListenPort == 0 ? "-" : AndroidNodeTransport.ListenPort.ToString();
            BootstrapStatusLabel.Text = AndroidNodeTransport.IsBootstrapMode ? "ON" : "OFF";
            SeedUrlLabel.Text = SeedService.IsHttpRunning ? SeedService.SeedUrl : "-";
            EventsLabel.Text = state.EventsText;
        }
        catch (Exception ex)
        {
            NodeIdButton.Text = "-";
            NodeStatusLabel.Text = "Error";
            PortLabel.Text = "-";
            BootstrapStatusLabel.Text = "-";
            EventsLabel.Text = ex.Message;
        }
    }

    private async void OnCopyNodeIdClicked(object? sender, EventArgs e)
    {
        var nodeId = NodeState.LoadOrCreate().NodeId;
        await Clipboard.Default.SetTextAsync(nodeId);
        ActionStatusLabel.Text = "Node ID copied";
    }

    private async void OnRunCommand(object? sender, EventArgs e)
    {
        var command = CommandEntry.Text ?? string.Empty;
        CommandEntry.Text = string.Empty;
        ActionStatusLabel.Text = await NodeCommandProcessor.ExecuteAsync(command);
        RefreshNodeState();
    }

    private static Task OpenPageAsync(string route) => Shell.Current.GoToAsync(route);
    private async void OnServiceClicked(object? sender, EventArgs e) => await OpenPageAsync(nameof(ServicePage));
    private async void OnChatClicked(object? sender, EventArgs e) => await OpenPageAsync(nameof(ChatPage));
    private async void OnMailClicked(object? sender, EventArgs e) => await OpenPageAsync(nameof(MailPage));
    private async void OnProgramsClicked(object? sender, EventArgs e) => await OpenPageAsync(nameof(ProgramsPage));
    private async void OnFilesClicked(object? sender, EventArgs e) => await OpenPageAsync(nameof(FilesPage));
    private async void OnSecurityClicked(object? sender, EventArgs e) =>
        await OpenPageAsync(nameof(SecurityPage));
    private async void OnPictureIdentityClicked(object? sender, EventArgs e) =>
        await OpenPageAsync(nameof(PictureIdentityPage));

    private async Task RefreshPictureIdentityAsync()
    {
        try
        {
            var artifact = await PictureIdentityService.EnsureOwnAsync();
            PictureIdentityButton.Source = PictureIdentityService.FreshSource(artifact.PreviewPath);
        }
        catch (Exception ex)
        {
            NodeState.Log("PICTURE_IDENTITY_FAIL", ex.GetType().Name + ": " + ex.Message);
        }
    }

    private async Task RunBootstrapDiscoveryAsync()
    {
        ActionStatusLabel.Text = "Contacting bootstrap nodes...";
        try
        {
            var result = await AndroidNodeTransport.StartBootstrapDiscoveryAsync();
            RefreshNodeState();
            ActionStatusLabel.Text = result.Message;
        }
        catch (Exception ex)
        {
            NodeState.AppendEvent($"BOOTSTRAP_START_FAIL {ex.GetType().Name}: {ex.Message}");
            RefreshNodeState();
            ActionStatusLabel.Text = "bootstrap startup failed";
        }
    }
}

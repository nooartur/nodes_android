namespace nodes_android;

public sealed class PictureIdentityPage : ContentPage
{
    private readonly Image picture = new() { HeightRequest = 420, Aspect = Aspect.AspectFit };
    private readonly Label ownInfo = new() { FontFamily = "monospace", FontSize = 12 };
    private readonly Entry nodeId = new() { Placeholder = "Foreign node_id", FontFamily = "monospace" };
    private readonly Entry logBytes = new() { Placeholder = "Log size in bytes", Keyboard = Keyboard.Numeric };
    private readonly Label status = OperatorUi.Caption(string.Empty);

    public PictureIdentityPage()
    {
        Title = "Picture Identity";
        BackgroundColor = Color.FromArgb("#F7F8FA");
        var recreate = new Button { Text = "Recreate my picture" };
        recreate.Clicked += async (_, _) => await ShowOwnAsync(true);
        var simulate = new Button { Text = "Simulate foreign picture" };
        simulate.Clicked += async (_, _) => await SimulateAsync();
        Content = OperatorUi.PageBody(
            OperatorUi.Heading("Picture Identity"),
            OperatorUi.Caption("Deterministic visual identity based on node_id and the size of its permanent log."),
            OperatorUi.Panel(picture),
            ownInfo,
            recreate,
            OperatorUi.Caption("Foreign picture emulator"),
            nodeId,
            logBytes,
            simulate,
            status);
    }

    protected override async void OnAppearing()
    {
        base.OnAppearing();
        await ShowOwnAsync(false);
    }

    private async Task ShowOwnAsync(bool force)
    {
        try
        {
            status.Text = force ? "Recreating picture..." : "Loading picture...";
            var artifact = force
                ? await PictureIdentityService.EnsureOwnAsync(true)
                : await PictureIdentityService.GetOwnAsync();
            picture.Source = PictureIdentityService.FreshSource(artifact.LargePath);
            ownInfo.Text = $"Node ID: {artifact.NodeId}\nLog: {artifact.LogBytes} bytes\nPoints: {artifact.PointCount}";
            nodeId.Text ??= artifact.NodeId;
            logBytes.Text ??= artifact.LogBytes.ToString();
            status.Text = force ? "Picture recreated" : string.Empty;
        }
        catch (Exception ex)
        {
            status.Text = ex.Message;
            NodeState.Log("PICTURE_IDENTITY_FAIL", ex.GetType().Name + ": " + ex.Message);
        }
    }

    private async Task SimulateAsync()
    {
        if (!long.TryParse(logBytes.Text, out var bytes) || bytes < 0)
        {
            status.Text = "Enter a non-negative log size in bytes";
            return;
        }
        try
        {
            status.Text = "Simulating picture...";
            var artifact = await PictureIdentityService.SimulateAsync(nodeId.Text ?? string.Empty, bytes);
            picture.Source = PictureIdentityService.FreshSource(artifact.LargePath);
            ownInfo.Text = $"SIMULATION\nNode ID: {artifact.NodeId}\nLog: {artifact.LogBytes} bytes\nPoints: {artifact.PointCount}";
            status.Text = "Foreign picture simulated; own picture was not changed";
        }
        catch (Exception ex)
        {
            status.Text = ex.Message;
        }
    }
}

using Microsoft.Maui.Controls.Shapes;

namespace nodes_android;

public sealed class VpnTitleView : ContentView
{
    private readonly Image brand = new()
    {
        Source = "noods_label.png",
        HeightRequest = 32,
        WidthRequest = 130,
        Aspect = Aspect.AspectFit,
        HorizontalOptions = LayoutOptions.Start,
        VerticalOptions = LayoutOptions.Center
    };
    private readonly Label title = new()
    {
        FontSize = 18,
        FontAttributes = FontAttributes.Bold,
        VerticalTextAlignment = TextAlignment.Center,
        LineBreakMode = LineBreakMode.TailTruncation
    };
    private readonly Label badgeText = new()
    {
        Text = "VPN on",
        TextColor = Color.FromArgb("#166534"),
        FontSize = 11,
        FontAttributes = FontAttributes.Bold
    };
    private readonly Border badge;
    private readonly IDispatcherTimer timer;

    public VpnTitleView()
    {
        badge = new Border
        {
            IsVisible = false,
            Padding = new Thickness(7, 3),
            Stroke = Color.FromArgb("#166534"),
            BackgroundColor = Color.FromArgb("#DCFCE7"),
            StrokeShape = new RoundRectangle { CornerRadius = 4 },
            Content = badgeText
        };
        Content = new Grid
        {
            ColumnDefinitions =
            {
                new ColumnDefinition(GridLength.Star),
                new ColumnDefinition(GridLength.Auto)
            },
            Children = { brand, title, badge.Column(1) }
        };
        timer = Dispatcher.CreateTimer();
        timer.Interval = TimeSpan.FromSeconds(1);
        timer.Tick += (_, _) => Refresh();
        Loaded += (_, _) => { Refresh(); timer.Start(); };
        Unloaded += (_, _) => timer.Stop();
    }

    private void Refresh()
    {
        var page = Shell.Current?.CurrentPage;
        var pageTitle = page?.Title ?? "2P2 Node";
        var showBrand = page is MainPage || pageTitle == "Home" || pageTitle == "2P2 Node";
        brand.IsVisible = showBrand;
        title.IsVisible = !showBrand;
        title.Text = pageTitle;
        var state = SystemTunnel.Current.Status.State;
        badge.IsVisible = state is SystemTunnelState.Running or SystemTunnelState.Blocked;
        var blocked = state == SystemTunnelState.Blocked;
        badgeText.Text = blocked ? "VPN blocked" : "VPN on";
        badgeText.TextColor = Color.FromArgb(blocked ? "#991B1B" : "#166534");
        badge.BackgroundColor = Color.FromArgb(blocked ? "#FEE2E2" : "#DCFCE7");
        badge.Stroke = Color.FromArgb(blocked ? "#991B1B" : "#166534");
    }
}

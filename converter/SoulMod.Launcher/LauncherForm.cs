namespace SoulMod.Launcher;

internal sealed class LauncherForm : Form
{
    private readonly TextBox _installPath = new() { Dock = DockStyle.Top, PlaceholderText = "DELTARUNE install folder" };
    private readonly TextBox _packagePath = new() { Dock = DockStyle.Top, PlaceholderText = ".soulmod package" };
    private readonly Label _status = new() { Dock = DockStyle.Top, AutoSize = true, Text = "Select a game and package." };

    public LauncherForm()
    {
        Text = "SoulMod Launcher";
        Width = 560;
        Controls.Add(new Button { Dock = DockStyle.Top, Text = "Install and Launch" });
        Controls.Add(_status);
        Controls.Add(_packagePath);
        Controls.Add(_installPath);
        ((Button)Controls[0]).Click += InstallAndLaunch;
        Load += DetectGame;
    }

    private void DetectGame(object? sender, EventArgs args)
    {
        GamePathDetectionResult detection = new GamePathDetector().Detect();
        _status.Text = detection switch
        {
            GamePathDetectionResult.Detected result => $"Detected: {result.InstallPath}",
            GamePathDetectionResult.ManualPathRequired manual => $"{manual.Reason}: choose the game folder.",
            _ => throw new InvalidOperationException("unreachable GamePathDetectionResult"),
        };
        if (detection is GamePathDetectionResult.Detected detected)
            _installPath.Text = detected.InstallPath;
    }

    private void InstallAndLaunch(object? sender, EventArgs args)
    {
        string managedRoot = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "SoulMod", "execution-copy");
        LauncherOutcome outcome = new LauncherService().InstallAndLaunch(new LauncherRequest(_installPath.Text, managedRoot, [_packagePath.Text]));
        _status.Text = outcome switch
        {
            LauncherOutcome.Launched launched => $"Launched managed copy: {launched.Copy.ManagedRootPath}",
            LauncherOutcome.Failed failed => $"{failed.Failure.Reason}: {failed.Failure.Message}",
            _ => throw new InvalidOperationException("unreachable LauncherOutcome"),
        };
    }
}

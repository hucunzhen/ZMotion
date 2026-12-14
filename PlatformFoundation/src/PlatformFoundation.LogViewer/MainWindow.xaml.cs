using System.Collections.ObjectModel;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Threading;
using PlatformFoundation.Logging;
using PlatformFoundation.Logging.Catalog;

namespace PlatformFoundation.LogViewer;

public partial class MainWindow : Window
{
    private readonly ObservableCollection<AppLogRow> _appRows = [];
    private readonly ObservableCollection<AuditLogRow> _auditRows = [];
    private readonly DispatcherTimer _followTimer;
    private List<AppLogRow> _appAll = [];
    private List<AuditLogRow> _auditAll = [];
    private int _searchIndex = -1;
    private string _lastSearch = "";
    private bool _filtersReady;

    public MainWindow()
    {
        InitializeComponent();
        _filtersReady = true;
        GridApp.ItemsSource = _appRows;
        GridAudit.ItemsSource = _auditRows;

        var today = DateTime.Today;
        DateFrom.SelectedDate = today;
        DateTo.SelectedDate = today;
        LogRootBox.Text = App.Cli.LogRoot;
        if (!string.IsNullOrWhiteSpace(App.Cli.Query))
            SearchBox.Text = App.Cli.Query;
        if (App.Cli.AuditMode)
            ModeTabs.SelectedIndex = 1;

        _followTimer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(2) };
        _followTimer.Tick += (_, _) => LoadLogs(mergeFollow: true);

        Loaded += (_, _) =>
        {
            RefreshAppsList();
            if (!string.IsNullOrWhiteSpace(App.Cli.AppName))
            {
                foreach (var item in AppsList.Items)
                {
                    if (string.Equals(item?.ToString(), App.Cli.AppName, StringComparison.OrdinalIgnoreCase))
                    {
                        AppsList.SelectedItem = item;
                        break;
                    }
                }
            }
            if (AppsList.SelectedItem == null && AppsList.Items.Count > 0)
                AppsList.SelectedIndex = 0;
            OnLoad(null!, null!);
        };
    }

    private bool IsAuditMode => ModeTabs.SelectedIndex == 1;

    private void RefreshAppsList()
    {
        var root = LogRootBox.Text.Trim();
        var apps = LogPaths.ListApplicationNames(root);
        AppsList.ItemsSource = apps;
    }

    private void OnApplyRoot(object sender, RoutedEventArgs e)
    {
        LogRootBox.Text = LogPaths.ResolveLogRoot(LogRootBox.Text);
        RefreshAppsList();
    }

    private void OnOpenFolder(object sender, RoutedEventArgs e)
    {
        var root = LogRootBox.Text.Trim();
        Directory.CreateDirectory(root);
        Process.Start(new ProcessStartInfo { FileName = root, UseShellExecute = true });
    }

    private void OnAppsListChanged(object sender, SelectionChangedEventArgs e) => ApplyFilters();

    private void OnModeTabChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!_filtersReady || GridApp == null)
            return;
        var audit = IsAuditMode;
        GridApp.Visibility = audit ? Visibility.Collapsed : Visibility.Visible;
        GridAudit.Visibility = audit ? Visibility.Visible : Visibility.Collapsed;
        AppFilterPanel.Visibility = audit ? Visibility.Collapsed : Visibility.Visible;
        AuditFilterPanel.Visibility = audit ? Visibility.Visible : Visibility.Collapsed;
        LoadLogs();
    }

    private void OnLoad(object sender, RoutedEventArgs e) => LoadLogs();

    private void OnFollowChanged(object sender, RoutedEventArgs e)
    {
        if (FollowChk.IsChecked == true)
            _followTimer.Start();
        else
            _followTimer.Stop();
    }

    private void LoadLogs(bool mergeFollow = false)
    {
        if (AppsList.SelectedItem is not string app)
        {
            HitCountText.Text = "请选择应用";
            return;
        }

        try
        {
            LoadLogsCore(mergeFollow, app);
        }
        catch (IOException ex)
        {
            HitCountText.Text = "读取日志失败（文件可能被占用）: " + ex.Message;
        }
        catch (UnauthorizedAccessException ex)
        {
            HitCountText.Text = "读取日志失败: " + ex.Message;
        }
    }

    private void LoadLogsCore(bool mergeFollow, string app)
    {
        var root = LogRootBox.Text.Trim();
        var from = DateFrom.SelectedDate ?? DateTime.Today;
        var to = DateTo.SelectedDate ?? from;
        if (to < from)
            (from, to) = (to, from);

        if (IsAuditMode)
            LoadAudit(root, app, DateOnly.FromDateTime(from), DateOnly.FromDateTime(to), mergeFollow);
        else
            LoadApp(root, app, DateOnly.FromDateTime(from), DateOnly.FromDateTime(to), mergeFollow);
    }

    private void LoadApp(string root, string app, DateOnly from, DateOnly to, bool mergeFollow)
    {
        if (!mergeFollow)
            _appAll = [];

        for (var d = from; d <= to; d = d.AddDays(1))
        {
            var path = LogPaths.AppLogFilePath(root, app, d);
            if (!File.Exists(path))
                continue;
            var startLine = mergeFollow && _appAll.Count > 0 ? _appAll[^1].SourceLine : 0;
            var batch = new List<AppLogRow>();
            foreach (var line in LogFileReader.ReadAppLogLines(path))
            {
                if (mergeFollow && line.SourceLineNumber <= startLine && d == DateOnly.FromDateTime(DateFrom.SelectedDate ?? DateTime.Today))
                    continue;
                batch.Add(AppLogRow.From(line));
            }
            if (mergeFollow)
                _appAll.AddRange(batch);
            else
                _appAll.AddRange(batch);
        }

        ApplyFilters();
    }

    private void LoadAudit(string root, string app, DateOnly from, DateOnly to, bool mergeFollow)
    {
        if (!mergeFollow)
            _auditAll = [];

        for (var d = from; d <= to; d = d.AddDays(1))
        {
            var path = LogPaths.AuditLogFilePath(root, app, d);
            if (!File.Exists(path))
                continue;
            var startLine = mergeFollow && _auditAll.Count > 0 ? _auditAll[^1].SourceLine : 0;
            var batch = new List<AuditLogRow>();
            foreach (var (num, rec, raw) in LogFileReader.ReadAuditLines(path))
            {
                if (mergeFollow && num <= startLine && d == DateOnly.FromDateTime(DateFrom.SelectedDate ?? DateTime.Today))
                    continue;
                batch.Add(AuditLogRow.From(num, rec, raw));
            }
            if (mergeFollow)
                _auditAll.AddRange(batch);
            else
                _auditAll.AddRange(batch);
        }

        ApplyFilters();
    }

    private void OnFilterChanged(object sender, RoutedEventArgs e) => ApplyFilters();

    private void OnFilterTextChanged(object sender, TextChangedEventArgs e) => ApplyFilters();

    private void ApplyFilters()
    {
        if (!_filtersReady || SearchBox == null || HitCountText == null)
            return;
        var q = SearchBox.Text.Trim();
        if (IsAuditMode)
        {
            var result = (ResultFilter.SelectedItem as ComboBoxItem)?.Content?.ToString();
            var cat = AuditCatFilter.Text.Trim();
            var action = ActionFilter.Text.Trim();
            var filtered = _auditAll.Where(r =>
            {
                if (result is "ok" or "fail" && !string.Equals(r.Result, result, StringComparison.OrdinalIgnoreCase))
                    return false;
                if (cat.Length > 0 && (r.Cat?.Contains(cat, StringComparison.OrdinalIgnoreCase) != true))
                    return false;
                if (action.Length > 0 && (r.Action?.Contains(action, StringComparison.OrdinalIgnoreCase) != true))
                    return false;
                if (q.Length > 0 && !r.MatchesSearch(q))
                    return false;
                return true;
            }).ToList();
            _auditRows.Clear();
            foreach (var r in filtered)
                _auditRows.Add(r);
            HitCountText.Text = $"显示 {filtered.Count} / 共 {_auditAll.Count} 条操作记录";
        }
        else
        {
            var allowed = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            if (LvlTrace.IsChecked == true) allowed.Add("TRACE");
            if (LvlDebug.IsChecked == true) allowed.Add("DEBUG");
            if (LvlInfo.IsChecked == true) allowed.Add("INFO");
            if (LvlWarn.IsChecked == true) allowed.Add("WARN");
            if (LvlError.IsChecked == true) allowed.Add("ERROR");
            var cat = CategoryFilter.Text.Trim();
            var filtered = _appAll.Where(r =>
            {
                var lvl = r.Level?.ToUpperInvariant() ?? "";
                if (lvl.Length > 0 && !allowed.Contains(lvl))
                    return false;
                if (cat.Length > 0 && (r.Category?.Contains(cat, StringComparison.OrdinalIgnoreCase) != true))
                    return false;
                if (q.Length > 0 && !r.MatchesSearch(q))
                    return false;
                return true;
            }).ToList();
            _appRows.Clear();
            foreach (var r in filtered)
                _appRows.Add(r);
            HitCountText.Text = $"显示 {filtered.Count} / 共 {_appAll.Count} 条程序日志";
        }
        _searchIndex = -1;
    }

    private void OnRowSelected(object sender, SelectionChangedEventArgs e)
    {
        if (IsAuditMode)
        {
            if (GridAudit.SelectedItem is AuditLogRow ar)
                DetailBox.Text = ar.Raw;
        }
        else if (GridApp.SelectedItem is AppLogRow appRow)
            DetailBox.Text = appRow.Raw;
    }

    private void OnSearchKeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Enter)
            OnSearch(sender, e);
    }

    private void OnSearch(object sender, RoutedEventArgs e)
    {
        _lastSearch = SearchBox.Text.Trim();
        _searchIndex = -1;
        ApplyFilters();
        OnSearchNext(sender, e);
    }

    private void OnSearchNext(object sender, RoutedEventArgs e)
    {
        var q = _lastSearch;
        if (string.IsNullOrEmpty(q))
            q = SearchBox.Text.Trim();
        if (q.Length == 0)
            return;

        if (IsAuditMode)
        {
            for (var i = _searchIndex + 1; i < _auditRows.Count; i++)
            {
                if (!_auditRows[i].MatchesSearch(q))
                    continue;
                _searchIndex = i;
                GridAudit.SelectedIndex = i;
                GridAudit.ScrollIntoView(_auditRows[i]);
                return;
            }
            _searchIndex = -1;
            MessageBox.Show("没有更多匹配项。", "搜索");
        }
        else
        {
            for (var i = _searchIndex + 1; i < _appRows.Count; i++)
            {
                if (!_appRows[i].MatchesSearch(q))
                    continue;
                _searchIndex = i;
                GridApp.SelectedIndex = i;
                GridApp.ScrollIntoView(_appRows[i]);
                return;
            }
            _searchIndex = -1;
            MessageBox.Show("没有更多匹配项。", "搜索");
        }
    }
}

public sealed class AppLogRow
{
    public int SourceLine { get; init; }
    public string Raw { get; init; } = "";
    public string TimeText { get; init; } = "";
    public string? Level { get; init; }
    public string? Category { get; init; }
    public string? Message { get; init; }

    public static AppLogRow From(PlatformFoundation.Logging.Parsing.AppLogLine line) => new()
    {
        SourceLine = line.SourceLineNumber,
        Raw = line.Raw,
        TimeText = line.Timestamp?.ToString("yyyy-MM-dd HH:mm:ss.fff") ?? "",
        Level = line.Level,
        Category = line.Category,
        Message = line.Message,
    };

    public bool MatchesSearch(string q) =>
        Raw.Contains(q, StringComparison.OrdinalIgnoreCase);
}

public sealed class AuditLogRow
{
    public int SourceLine { get; init; }
    public string Raw { get; init; } = "";
    public string TimeText { get; init; } = "";
    public string User { get; init; } = "";
    public string Cat { get; init; } = "";
    public string Action { get; init; } = "";
    public string Target { get; init; } = "";
    public string Result { get; init; } = "";
    public string Summary { get; init; } = "";

    public static AuditLogRow From(int line, AuditRecord rec, string raw) => new()
    {
        SourceLine = line,
        Raw = raw,
        TimeText = rec.Ts == DateTimeOffset.MinValue ? "" : rec.Ts.ToString("yyyy-MM-dd HH:mm:ss.fff"),
        User = rec.User,
        Cat = rec.Cat,
        Action = rec.Action,
        Target = rec.Target ?? "",
        Result = rec.Result,
        Summary = rec.Summary,
    };

    public bool MatchesSearch(string q) =>
        Raw.Contains(q, StringComparison.OrdinalIgnoreCase);
}
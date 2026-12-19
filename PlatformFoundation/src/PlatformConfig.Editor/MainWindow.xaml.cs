using System.Collections.ObjectModel;
using System.IO;
using System.Text.Json.Nodes;
using System.Windows;
using System.Windows.Controls;
using Microsoft.Win32;
using PlatformConfig.Editor.Native;
using PlatformFoundation.Logging;

namespace PlatformConfig.Editor;

public partial class MainWindow : Window
{
    private readonly ConfigJsonDocument _document = new();
    private ConfigTreeItem? _treeRoot;
    private ConfigTreeItem? _selectedTreeItem;
    private readonly ObservableCollection<JsonPropertyRow> _propertyRows = new();
    private bool _suppressRowCommit;

    private static readonly string[] AddTypeChoices = ["string", "number", "boolean", "object", "array"];

    public MainWindow()
    {
        InitializeComponent();
        PropertyGrid.ItemsSource = _propertyRows;
        var path = !string.IsNullOrWhiteSpace(App.StartupConfigPath) && File.Exists(App.StartupConfigPath)
            ? App.StartupConfigPath
            : ResolveDefaultConfigPath();
        PathBox.Text = path;
        Loaded += (_, _) => ReloadFromDisk();
    }

    private void TryMergeMissingFromExample(string configPath, JsonObject root)
    {
        var dir = Path.GetDirectoryName(configPath) ?? "";
        var example = Path.Combine(dir, "appsettings.json.example");
        if (!File.Exists(example))
            example = Path.Combine(AppContext.BaseDirectory, "config", "appsettings.json.example");
        if (!File.Exists(example))
            return;
        try
        {
            var template = JsonNode.Parse(File.ReadAllText(example)) as JsonObject;
            if (template is null)
                return;
            if (!ConfigMerger.MergeMissingKeys(root, template))
                return;
            StatusText.Text = "已从 appsettings.json.example 补全缺失字段（如 motion.toolOffsetJson），保存后写入磁盘";
        }
        catch
        {
            // ignore
        }
    }

    private static string ResolveDefaultConfigPath()
    {
        var envCfg = Environment.GetEnvironmentVariable("ZMOTION_CONFIG_ROOT");
        if (!string.IsNullOrWhiteSpace(envCfg))
        {
            try
            {
                var fromEnv = Path.Combine(Path.GetFullPath(envCfg.Trim()), "appsettings.json");
                if (File.Exists(fromEnv))
                    return fromEnv;
            }
            catch
            {
                // ignore
            }
        }

        var pfHome = Environment.GetEnvironmentVariable("PLATFORM_FOUNDATION_HOME")
                     ?? Environment.GetEnvironmentVariable("PLATFORM_CONFIG_EDITOR_HOME");
        if (!string.IsNullOrWhiteSpace(pfHome))
        {
            try
            {
                var fromPf = Path.Combine(Path.GetFullPath(pfHome.Trim()), "config", "appsettings.json");
                if (File.Exists(fromPf))
                    return fromPf;
            }
            catch
            {
                // ignore
            }
        }

        var baseDir = AppContext.BaseDirectory;
        var candidates = new[]
        {
            Path.Combine(baseDir, "config", "appsettings.json"),
            Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "..", "config", "appsettings.json")),
            Path.GetFullPath(Path.Combine(baseDir, "..", "..", "..", "config", "appsettings.json")),
            Path.GetFullPath(Path.Combine(Directory.GetCurrentDirectory(), "config", "appsettings.json")),
        };
        foreach (var c in candidates)
        {
            if (File.Exists(c))
                return c;
        }
        return candidates[^1];
    }

    private void OnBrowse(object sender, RoutedEventArgs e)
    {
        var dlg = new OpenFileDialog
        {
            Filter = "JSON|*.json|All|*.*",
            FileName = Path.GetFileName(PathBox.Text.Trim()),
            InitialDirectory = Path.GetDirectoryName(PathBox.Text.Trim()) ?? "",
        };
        if (dlg.ShowDialog() == true)
        {
            PathBox.Text = dlg.FileName;
            ReloadFromDisk();
        }
    }

    private void OnReload(object sender, RoutedEventArgs e) => ReloadFromDisk();

    private void ReloadFromDisk()
    {
        var path = PathBox.Text.Trim();
        PlatformConfigNative.EnsureConfigPath(path);
        try
        {
            if (!File.Exists(path))
            {
                StatusText.Text = "文件不存在，将使用空对象。";
                _document.Root = new JsonObject();
            }
            else
            {
                _document.LoadFromFile(path);
                if (_document.Root is JsonObject rootObj)
                    TryMergeMissingFromExample(path, rootObj);
                var rc = PlatformConfigNative.PCFG_Load();
                if (rc != 0)
                {
                    var err = PlatformConfigNative.PtrUtf8(PlatformConfigNative.PCFG_GetLastError());
                    StatusText.Text = $"C++ 加载 rc={rc}: {err}（仍显示文件内容）";
                }
                else
                    StatusText.Text = $"已加载 · {PlatformConfigNative.PtrUtf8(PlatformConfigNative.PCFG_GetVersion())}";
            }
        }
        catch (Exception ex)
        {
            MessageBox.Show(ex.Message, "读取失败", MessageBoxButton.OK, MessageBoxImage.Error);
            StatusText.Text = "读取失败";
            return;
        }

        RebuildTree();
        UpdateJsonPreview();
    }

    private void RebuildTree()
    {
        _treeRoot = ConfigTreeItem.Build(_document.Root);
        ConfigTree.ItemsSource = new[] { _treeRoot };
        if (_treeRoot.Children.Count > 0)
            ExpandFirstLevel(ConfigTree);
        _selectedTreeItem = _treeRoot;
        LoadPropertyGridForSelection(_treeRoot);
    }

    private static void ExpandFirstLevel(ItemsControl tree)
    {
        foreach (var item in tree.Items)
        {
            if (tree.ItemContainerGenerator.ContainerFromItem(item) is TreeViewItem tvi)
            {
                tvi.IsExpanded = true;
                break;
            }
        }
    }

    private void OnTreeSelectionChanged(object sender, RoutedPropertyChangedEventArgs<object> e)
    {
        if (e.NewValue is not ConfigTreeItem item)
            return;
        _selectedTreeItem = item;
        LoadPropertyGridForSelection(item);
    }

    private void LoadPropertyGridForSelection(ConfigTreeItem item)
    {
        _suppressRowCommit = true;
        _propertyRows.Clear();
        switch (item.Node)
        {
        case JsonObject obj:
            SelectionHint.Text = "编辑对象的字段（名称、值、类型）。对象/数组类型请在树中展开继续编辑。";
            var objectPath = item.JsonPathForProperties();
            foreach (var prop in obj.OrderBy(p => p.Key, StringComparer.Ordinal))
            {
                var row = new JsonPropertyRow(prop.Key, prop.Value!, keyReadOnly: false, OnPropertyRowChanged)
                {
                    UnitHint = MotionDisplayUnits.ConfigFieldUnitHint(objectPath, prop.Key) ?? "",
                };
                _propertyRows.Add(row);
            }
            break;
        case JsonArray arr:
            SelectionHint.Text = "数组子项：名称列为序号，不可改名。";
            for (var i = 0; i < arr.Count; i++)
            {
                var child = arr[i];
                if (child is null)
                    continue;
                var row = new JsonPropertyRow(i.ToString(), child, keyReadOnly: true, OnPropertyRowChanged)
                {
                    UnitHint = "",
                };
                _propertyRows.Add(row);
            }
            break;
        case JsonValue:
            SelectionHint.Text = "标量节点：在父对象的表格中修改其「值」列。";
            break;
        default:
            SelectionHint.Text = "选择对象或数组以编辑。";
            break;
        }
        _suppressRowCommit = false;
        UpdateToolbarState(item);
    }

    private void UpdateToolbarState(ConfigTreeItem item)
    {
        AddFieldButton.IsEnabled = item.Node is JsonObject;
        AddArrayItemButton.IsEnabled = item.Node is JsonArray;
        DeleteNodeButton.IsEnabled = item.CanDelete;
        var label = FindAncestorKey(item, "events") ?? FindAncestorKey(item, "samples");
        AddCatalogEntryButton.IsEnabled = label is not null && (item.Node is JsonObject || item.KeyInParent == label);
    }

    private static string? FindAncestorKey(ConfigTreeItem item, string key)
    {
        for (var p = item; p is not null; p = p.Parent)
        {
            if (p.KeyInParent == key)
                return key;
        }
        return null;
    }

    private void OnPropertyRowChanged(JsonPropertyRow row)
    {
        if (_suppressRowCommit || _selectedTreeItem is null)
            return;
        CommitPropertyRow(row);
    }

    private void OnPropertyGridCellEditEnding(object sender, DataGridCellEditEndingEventArgs e)
    {
        if (_suppressRowCommit || e.Row.Item is not JsonPropertyRow row)
            return;
        Dispatcher.BeginInvoke(() => CommitPropertyRow(row));
    }

    private void CommitPropertyRow(JsonPropertyRow row)
    {
        if (_selectedTreeItem?.Node is JsonObject obj)
        {
            if (row.OriginalKey != row.Key)
            {
                if (!ConfigNodeEditor.TryRenameProperty(obj, row.OriginalKey, row.Key, out var renameErr))
                {
                    MessageBox.Show(renameErr, "重命名失败", MessageBoxButton.OK, MessageBoxImage.Warning);
                    row.RefreshFromNode();
                    return;
                }
                row.MarkKeyCommitted();
            }
            if (!row.TryApplyValueToNode(out var valErr))
            {
                MessageBox.Show(valErr, "值无效", MessageBoxButton.OK, MessageBoxImage.Warning);
                row.RefreshFromNode();
                return;
            }
            obj[row.Key] = row.Node;
        }
        else if (_selectedTreeItem?.Node is JsonArray arr && int.TryParse(row.Key, out var idx) &&
                 idx >= 0 && idx < arr.Count)
        {
            if (!row.TryApplyValueToNode(out var valErr))
            {
                MessageBox.Show(valErr, "值无效", MessageBoxButton.OK, MessageBoxImage.Warning);
                row.RefreshFromNode();
                return;
            }
            arr[idx] = row.Node;
        }
        if (_treeRoot is not null)
            ConfigTreeItem.RebuildChildren(_treeRoot);
        UpdateJsonPreview();
    }

    private void OnAddField(object sender, RoutedEventArgs e)
    {
        if (_selectedTreeItem?.Node is not JsonObject obj)
            return;
        var keyDlg = PromptInput("新字段名", "name");
        if (string.IsNullOrWhiteSpace(keyDlg))
            return;
        var kind = PromptType();
        if (kind is null)
            return;
        if (!ConfigNodeEditor.TryAddProperty(obj, keyDlg, kind, out var err))
        {
            MessageBox.Show(err, "添加失败", MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }
        RefreshAfterEdit();
        ReselectParentNode();
    }

    private void OnAddArrayItem(object sender, RoutedEventArgs e)
    {
        if (_selectedTreeItem?.Node is not JsonArray arr)
            return;
        var kind = PromptType();
        if (kind is null)
            return;
        ConfigNodeEditor.AddArrayItem(arr, kind);
        RefreshAfterEdit();
        ReselectParentNode();
    }

    private void OnAddCatalogEntry(object sender, RoutedEventArgs e)
    {
        var catalog = FindCatalogObject(_selectedTreeItem);
        if (catalog is null)
            return;
        var key = ConfigNodeEditor.NextNumericKey(catalog);
        catalog[key] = catalog.ContainsKey("0")
            ? catalog["0"]!.DeepClone()
            : new JsonObject { ["name"] = "New", ["kind"] = "table", ["index"] = 0 };
        if (catalog[key] is JsonObject entry)
        {
            entry["name"] = $"Item{key}";
            if (entry.ContainsKey("bit"))
                entry["bit"] = int.Parse(key);
        }
        ConfigValidator.SyncCatalogCounts(_document.Root);
        RefreshAfterEdit();
    }

    private static JsonObject? FindCatalogObject(ConfigTreeItem? item)
    {
        for (var p = item; p is not null; p = p.Parent)
        {
            if (p.KeyInParent is "events" or "samples" && p.Node is JsonObject o)
                return o;
        }
        return null;
    }

    private void OnDeleteNode(object sender, RoutedEventArgs e)
    {
        if (_selectedTreeItem is null || !_selectedTreeItem.CanDelete)
            return;
        if (MessageBox.Show($"删除「{_selectedTreeItem.Label}」？", "确认", MessageBoxButton.YesNo,
                MessageBoxImage.Question) != MessageBoxResult.Yes)
            return;
        var parent = _selectedTreeItem.Parent;
        if (!ConfigNodeEditor.TryRemoveChild(_selectedTreeItem, out var err))
        {
            MessageBox.Show(err, "删除失败", MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }
        ConfigValidator.SyncCatalogCounts(_document.Root);
        RefreshAfterEdit();
        if (parent is not null)
        {
            _selectedTreeItem = parent;
            LoadPropertyGridForSelection(parent);
        }
    }

    private void RefreshAfterEdit()
    {
        if (_treeRoot is null)
            return;
        ConfigTreeItem.RebuildChildren(_treeRoot);
        ConfigTree.ItemsSource = null;
        ConfigTree.ItemsSource = new[] { _treeRoot };
        UpdateJsonPreview();
        if (_selectedTreeItem is not null)
            LoadPropertyGridForSelection(_selectedTreeItem);
    }

    private void ReselectParentNode()
    {
        if (_selectedTreeItem is not null)
            LoadPropertyGridForSelection(_selectedTreeItem);
    }

    private void UpdateJsonPreview()
    {
        try
        {
            JsonPreviewBox.Text = _document.ToJsonText();
        }
        catch (Exception ex)
        {
            JsonPreviewBox.Text = ex.Message;
        }
    }

    private void OnApply(object sender, RoutedEventArgs e) => ApplyOrSave(saveFile: false);

    private void OnSave(object sender, RoutedEventArgs e) => ApplyOrSave(saveFile: true);

    private void ApplyOrSave(bool saveFile)
    {
        if (!TryCommitAllRows())
            return;

        ConfigValidator.SyncCatalogCounts(_document.Root);
        var json = _document.ToJsonText();
        if (!ConfigJsonDocument.TryFormat(json, out var formatted, out var fmtErr))
        {
            MessageBox.Show(fmtErr, "JSON 格式错误", MessageBoxButton.OK, MessageBoxImage.Warning);
            return;
        }

        var validationErrors = ConfigValidator.Validate(_document.Root);
        if (validationErrors.Count > 0)
        {
            var msg = string.Join(Environment.NewLine, validationErrors);
            var result = MessageBox.Show(
                msg + Environment.NewLine + Environment.NewLine + "仍要保存吗？",
                "配置校验",
                MessageBoxButton.YesNo,
                MessageBoxImage.Warning);
            if (result != MessageBoxResult.Yes)
                return;
        }

        json = formatted;
        var path = PathBox.Text.Trim();
        PlatformConfigNative.EnsureConfigPath(path);
        var setRc = PlatformConfigNative.PCFG_SetJson(json);
        if (setRc != 0)
        {
            var nativeErr = PlatformConfigNative.PtrUtf8(PlatformConfigNative.PCFG_GetLastError());
            MessageBox.Show($"PlatformConfig 拒绝配置：{nativeErr}", "C++ 校验失败", MessageBoxButton.OK,
                MessageBoxImage.Error);
            StatusText.Text = nativeErr;
            return;
        }

        if (!saveFile)
        {
            StatusText.Text = "已写入 C++ 内存（未保存文件）";
            UpdateJsonPreview();
            return;
        }

        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        var saveRc = PlatformConfigNative.PCFG_Save();
        StatusText.Text = saveRc == 0
            ? $"已保存 {path}"
            : $"保存失败 rc={saveRc}: {PlatformConfigNative.PtrUtf8(PlatformConfigNative.PCFG_GetLastError())}";
        if (saveRc == 0)
            UpdateJsonPreview();
    }

    private bool TryCommitAllRows()
    {
        foreach (var row in _propertyRows.ToList())
        {
            if (_selectedTreeItem?.Node is JsonObject)
                CommitPropertyRow(row);
            else if (_selectedTreeItem?.Node is JsonArray)
                CommitPropertyRow(row);
        }
        return true;
    }

    private string? PromptInput(string title, string defaultValue)
    {
        var dlg = new SimplePromptDialog(title, defaultValue, multiline: false, comboItems: null) { Owner = this };
        return dlg.ShowDialog() == true ? dlg.ResultText : null;
    }

    private string? PromptType()
    {
        var dlg = new SimplePromptDialog("新节点类型", "string", multiline: false, comboItems: AddTypeChoices)
        {
            Owner = this,
        };
        return dlg.ShowDialog() == true ? dlg.ResultText : null;
    }
}
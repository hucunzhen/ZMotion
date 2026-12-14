using MotionFlow.Core;

namespace MotionFlow.Studio.Services;

/// <summary>算子库分组（MAUI CollectionView IsGrouped）。</summary>
public sealed class OperatorCatalogGroup : List<OperatorDef>
{
    public OperatorCatalogGroup(string categoryKey, IEnumerable<OperatorDef> items)
        : base(items)
        => CategoryKey = categoryKey;

    public string CategoryKey { get; }

    public string Title => OperatorCategoryNames.Display(CategoryKey);
}

public static class OperatorCatalogGrouping
{
    private static readonly string[] CategoryOrder =
        ["Traj", "Motion", "IO", "Safety", "Flow", "Data"];

    public static List<OperatorCatalogGroup> BuildGroups(IReadOnlyList<OperatorDef> catalog)
    {
        var rank = CategoryOrder
            .Select((key, index) => (key, index))
            .ToDictionary(x => x.key, x => x.index, StringComparer.Ordinal);

        return catalog
            .GroupBy(c => c.Category, StringComparer.Ordinal)
            .OrderBy(g => rank.TryGetValue(g.Key, out var i) ? i : 999)
            .ThenBy(g => g.Key, StringComparer.Ordinal)
            .Select(g => new OperatorCatalogGroup(
                g.Key,
                g.OrderBy(c => c.DisplayName, StringComparer.Ordinal)))
            .ToList();
    }
}
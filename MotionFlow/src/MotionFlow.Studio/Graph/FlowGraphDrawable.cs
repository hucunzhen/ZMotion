using Microsoft.Maui.Graphics;
using MotionFlow.Core;

namespace MotionFlow.Studio.Graph;

public sealed class FlowGraphDrawable : IDrawable
{
    public FlowGraphEditor? Editor { get; set; }

    public void Draw(ICanvas canvas, RectF dirtyRect)
    {
        if (Editor is null)
            return;
        Editor.Draw(canvas, dirtyRect);
    }
}
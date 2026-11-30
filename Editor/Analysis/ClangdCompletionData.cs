using ICSharpCode.AvalonEdit.Editing;
using ICSharpCode.AvalonEdit.Document;
using System.Windows.Media;

namespace WinOS_Editor.Analysis;

/// <summary>
/// Adapts a clangd completion item to AvalonEdit's completion interface.
/// </summary>
public sealed class ClangdCompletionData : ICSharpCode.AvalonEdit.CodeCompletion.ICompletionData
{
    public ClangdCompletionData(string label, string insertText, string description)
    {
        Content = label;
        Text = insertText;
        Description = string.IsNullOrWhiteSpace(description) ? label : description;
    }

    public ImageSource? Image => null;
    public string Text { get; }
    public object Content { get; }
    public object Description { get; }
    public double Priority => 0;

    public void Complete(TextArea textArea, ISegment segment, EventArgs e)
    {
        textArea.Document.Replace(segment, Text);
    }
}

using ICSharpCode.AvalonEdit;
using ICSharpCode.AvalonEdit.CodeCompletion;
using ICSharpCode.AvalonEdit.Editing;
using ICSharpCode.AvalonEdit.Highlighting;
using ICSharpCode.AvalonEdit.Highlighting.Xshd;
using Microsoft.Win32;
using System.Diagnostics;
using System.IO;
using System.Text.Json;
using System.Security.Cryptography;
using System.Text;
using System.Collections.ObjectModel;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Xml;
using WinOS_Editor.Analysis;
using WinOS_Editor.Build;
using WinOS_Editor.toolchains;

namespace WinOS_Editor
{
    public partial class MainWindow : Window
    {
        private void FWTreeDoubleClick(object sender, System.Windows.Input.MouseButtonEventArgs e)
        {
            if (FWTree.SelectedItem is not TreeViewItem item)
                return;

            if (item.Tag is Symbol symbol)
                NavigateToSymbol(symbol);
        }

        private void ProjectTreeDoubleClick(object sender, System.Windows.Input.MouseButtonEventArgs e)
        {
            if (ProjectTree.SelectedItem is not TreeViewItem item)
                return;

            if (item.Tag is string filePath)
            {
                if (File.Exists(filePath))
                    OpenDocumentInEditor(filePath);

                return;
            }

            if (item.Tag is Symbol symbol)
                NavigateToSymbol(symbol);
        }

        private static void UpdateTabHeader(TabItem tab, Document document)
        {
            if (tab.Header is DockPanel header &&
                header.Children.OfType<TextBlock>().FirstOrDefault() is TextBlock title)
            {
                title.Text = document.FileName + (document.IsModified ? "*" : "");
            }
        }

        private void UpdateEditorStatus()
        {
            WorkspaceStatusText.Text = CurrentProject?.Name ?? "No project";

            if (EditorTabs.SelectedItem is not TabItem tab ||
                tab.Content is not TextEditor editor)
            {
                CaretStatusText.Text = "";
                return;
            }

            // Use AvalonEdit's logical caret location so CRLF and document edits
            // cannot leave the status display using a stale offset calculation.
            var location = editor.TextArea.Caret.Location;
            CaretStatusText.Text = $"Ln {location.Line}, Col {location.Column}";
        }

        private void CreateEditorTab(Document document)
        {
            TextEditor editor = new()
            {
                Name = "Code",
                Text = document.Content,
                FontSize = _editorFontSize,
                WordWrap = true,
                ShowLineNumbers = true,
                Margin = new(24, 4, 4, 4),
                Background = new SolidColorBrush(Color.FromRgb(30, 30, 30)),
                Foreground = new SolidColorBrush(Color.FromRgb(212, 212, 212)),
                BorderBrush = SystemColors.AccentColorDark2Brush,
                Cursor = Cursors.IBeam,
                VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                HorizontalScrollBarVisibility = ScrollBarVisibility.Auto,
                SyntaxHighlighting = HighlightingManager.Instance.GetDefinition("C++")
            };

            editor.Options.IndentationSize = 4;
            editor.Options.ConvertTabsToSpaces = true;
            // C++ indentation is handled explicitly in the editor key handler.
            // The C# strategy mis-indents paired-brace Enter operations.

            IHighlightingDefinition? cpp = HighlightingManager.Instance.GetDefinition("C++");

            if (cpp != null)
            {
                ApplyVisualStudioCppPalette(cpp);
                editor.SyntaxHighlighting = cpp;
            }

            SolidColorBrush lineNumberBrush =
                new(Color.FromRgb(133, 133, 133));

            foreach (LineNumberMargin margin in
                     editor.TextArea.LeftMargins.OfType<LineNumberMargin>())
            {
                //margin. = lineNumberBrush;
            }
            editor.PreviewMouseWheel += (_, e) =>
            {
                if ((Keyboard.Modifiers & ModifierKeys.Control) == 0)
                    return;

                _editorFontSize = Math.Clamp(_editorFontSize + (e.Delta > 0 ? 1 : -1), 8, 32);
                ApplyEditorZoom();
                SaveEditorSettings();
                e.Handled = true;
            };

            // Track raw touch points rather than enabling WPF manipulation on
            // the editor: this leaves ordinary one-finger taps free to position
            // the caret while two fingers perform pinch-to-zoom.
            editor.PreviewTouchDown += (_, e) =>
            {
                _editorTouchPoints[e.TouchDevice.Id] = e.GetTouchPoint(editor).Position;
                if (_editorTouchPoints.Count == 2)
                {
                    Point[] points = _editorTouchPoints.Values.ToArray();
                    _pinchStartDistance = TouchDistance(points[0], points[1]);
                    _pinchStartFontSize = _editorFontSize;
                }
            };
            editor.PreviewTouchMove += (_, e) =>
            {
                if (!_editorTouchPoints.ContainsKey(e.TouchDevice.Id))
                    return;

                _editorTouchPoints[e.TouchDevice.Id] = e.GetTouchPoint(editor).Position;
                if (_editorTouchPoints.Count != 2 || _pinchStartDistance <= 0)
                    return;

                Point[] points = _editorTouchPoints.Values.ToArray();
                double distance = TouchDistance(points[0], points[1]);
                _editorFontSize = Math.Clamp(
                    _pinchStartFontSize * distance / _pinchStartDistance, 8, 32);
                ApplyEditorZoom();
                e.Handled = true;
            };
            editor.PreviewTouchUp += (_, e) =>
            {
                bool wasPinching = _editorTouchPoints.Count == 2;
                _editorTouchPoints.Remove(e.TouchDevice.Id);
                if (wasPinching)
                {
                    SaveEditorSettings();
                    _pinchStartDistance = 0;
                    e.Handled = true;
                }
            };

            TextBlock title = new()
            {
                Text = document.FileName,
                VerticalAlignment = VerticalAlignment.Center,
                Margin = new Thickness(4, 0, 2, 0)
            };

            Button closeButton = new()
            {
                Content = "×",
                Tag = document,
                Width = 18,
                Height = 18,
                Padding = new Thickness(0),
                Margin = new Thickness(3, 0, 0, 0),
                Background = Brushes.Transparent,
                BorderThickness = new Thickness(0),
                Cursor = Cursors.Hand,
                Focusable = false,
                ToolTip = "Close tab"
            };

            DockPanel header = new() { LastChildFill = true };
            DockPanel.SetDock(closeButton, Dock.Right);
            header.Children.Add(closeButton);
            header.Children.Add(title);

            TabItem tab = new()
            {
                Header = header,
                Content = editor,
                Tag = document
            };

            closeButton.Click += (_, _) => CloseTab(tab);

            editor.Document.TextChanged += (_, _) =>
            {
                document.Content = editor.Text;
                _hierarchyRefreshPending = true;
                if (_clangdServer != null)
                    _ = _clangdServer.ChangeDocumentAsync(document.FilePath, editor.Text);
                else
                    _ = AnalyzeProjectAsync();
                document.IsModified = true;
                UpdateTabHeader(tab, document);
                UpdateEditorStatus();
            };

            editor.TextArea.SelectionChanged += (_, _) => UpdateEditorStatus();
            editor.TextArea.Caret.PositionChanged += (_, _) => UpdateEditorStatus();
            editor.GotKeyboardFocus += (_, _) => UpdateEditorStatus();
            editor.PreviewMouseUp += (_, _) => UpdateEditorStatus();
            editor.PreviewTouchUp += (_, _) => UpdateEditorStatus();

            editor.TextArea.TextEntered += (_, e) =>
            {
                if (e.Text.Length == 0)
                    return;

                // Do not spawn a completion window for every typed character.
                // On Windows this repeatedly disrupts the touch keyboard's input
                // session. Completion remains available on demand with Ctrl+Space.
                // Signature help is still requested for its explicit trigger chars.
                if (e.Text is "(" or ",")
                    _ = ShowSignatureHelpAsync(editor, automatic: true, triggerCharacter: e.Text);
            };

            // Pair brackets and quotes, wrapping any selected text.
            editor.PreviewTextInput += (_, e) =>
            {
                if (e.Text.Length != 1)
                    return;

                char typed = e.Text[0];
                char closing = typed switch
                {
                    '(' => ')',
                    '[' => ']',
                    '{' => '}',
                    '"' => '"',
                    '\'' => '\'',
                    _ => '\0'
                };

                if (closing != '\0')
                {
                    int selectionStart = editor.SelectionStart;
                    string selected = editor.SelectedText;

                    editor.SelectedText = typed + selected + closing;
                    editor.TextArea.Caret.Offset = selectionStart + 1 + selected.Length;
                    e.Handled = true;
                    return;
                }

                // Move over an existing closing character instead of duplicating it.
                if (typed is ')' or ']' or '}' or '"' or '\'')
                {
                    int caret = editor.TextArea.Caret.Offset;
                    if (caret < editor.Text.Length && editor.Text[caret] == typed)
                    {
                        editor.TextArea.Caret.Offset++;
                        e.Handled = true;
                    }
                }
            };

            editor.PreviewKeyDown += (_, e) =>
            {
                // Completion navigation must win over editor indentation and newline handling.
                if (_completionWindow is { IsVisible: true } completion &&
                    ReferenceEquals(completion.TextArea, editor.TextArea) &&
                    HandleCompletionKey(completion, e))
                    return;

                if (e.Key == Key.Enter)
                {
                    HandleEditorEnter(editor, e);
                    return;
                }

                if (e.Key == Key.Tab)
                {
                    HandleEditorTab(editor, e);
                    return;
                }

                if (e.Key != Key.Back || editor.SelectionLength != 0)
                    return;

                int backspaceCaret = editor.TextArea.Caret.Offset;
                if (backspaceCaret <= 0 || backspaceCaret >= editor.Text.Length)
                    return;

                char before = editor.Text[backspaceCaret - 1];
                char after = editor.Text[backspaceCaret];

                bool matchingPair =
                    (before == '(' && after == ')') ||
                    (before == '[' && after == ']') ||
                    (before == '{' && after == '}') ||
                    (before == '"' && after == '"') ||
                    (before == '\'' && after == '\'');

                if (matchingPair)
                {
                    editor.Document.Remove(backspaceCaret - 1, 2);
                    editor.TextArea.ClearSelection();
                    editor.TextArea.Caret.Offset = backspaceCaret - 1;
                    e.Handled = true;
                }
            };

            EditorTabs.Items.Add(tab);
            if (_clangdServer != null && IsCppSource(document.FilePath))
                _ = _clangdServer.OpenDocumentAsync(document.FilePath, editor.Text);
            EditorTabs.SelectedItem = tab;
            editor.Focus();
            UpdateEditorStatus();
        }

        private static double TouchDistance(Point a, Point b)
        {
            double dx = a.X - b.X;
            double dy = a.Y - b.Y;
            return Math.Sqrt(dx * dx + dy * dy);
        }

        private static bool HandleCompletionKey(CompletionWindow completion, KeyEventArgs e)
        {
            ListBox list = completion.CompletionList.ListBox;
            int count = list.Items.Count;
            if (count == 0)
                return false;

            int index = list.SelectedIndex < 0 ? 0 : list.SelectedIndex;
            switch (e.Key)
            {
                case Key.Up:
                    index = Math.Max(0, index - 1);
                    break;

                case Key.Down:
                    index = Math.Min(count - 1, index + 1);
                    break;

                case Key.PageUp:
                    index = Math.Max(0, index - Math.Max(1, (int)(list.ActualHeight / 44)));
                    break;

                case Key.PageDown:
                    index = Math.Min(count - 1, index + Math.Max(1, (int)(list.ActualHeight / 44)));
                    break;

                case Key.Home:
                    index = 0;
                    break;

                case Key.End:
                    index = count - 1;
                    break;

                case Key.Tab:
                case Key.Enter:
                    if (completion.CompletionList.SelectedItem != null)
                        completion.CompletionList.RequestInsertion(e);
                    e.Handled = true;
                    return true;

                case Key.Escape:
                    completion.Close();
                    e.Handled = true;
                    return true;

                default:
                    return false;
            }

            list.SelectedIndex = index;
            if (list.SelectedItem is ClangdCompletionData selected)
                completion.CompletionList.SelectedItem = selected;
            list.ScrollIntoView(list.SelectedItem);
            e.Handled = true;
            return true;
        }

        private static void HandleEditorEnter(TextEditor editor, KeyEventArgs e)
        {
            var document = editor.Document;
            int selectionStart = editor.SelectionStart;
            int selectionLength = editor.SelectionLength;
            int caretOffset = editor.TextArea.Caret.Offset;
            var line = document.GetLineByOffset(selectionStart);
            string lineText = document.GetText(line);
            int indentLength = 0;

            while (indentLength < lineText.Length &&
                   lineText[indentLength] is ' ' or '\t')
                indentLength++;

            string indent = lineText[..indentLength];
            string newline = line.DelimiterLength > 0
                ? document.GetText(line.EndOffset, line.DelimiterLength)
                : Environment.NewLine;

            bool betweenBraces = selectionLength == 0 &&
                caretOffset > 0 &&
                caretOffset < document.TextLength &&
                document.GetCharAt(caretOffset - 1) == '{' &&
                document.GetCharAt(caretOffset) == '}';

            bool afterOpeningBrace = selectionLength == 0 &&
                caretOffset > 0 &&
                document.GetCharAt(caretOffset - 1) == '{';

            string innerIndent = indent + new string(' ', editor.Options.IndentationSize);
            string insertion = betweenBraces
                ? newline + innerIndent + newline + indent
                : newline + (afterOpeningBrace ? innerIndent : indent);

            document.Replace(selectionStart, selectionLength, insertion);
            int newCaretOffset = selectionStart + newline.Length +
                (betweenBraces || afterOpeningBrace ? innerIndent.Length : indent.Length);
            editor.TextArea.ClearSelection();
            editor.TextArea.Caret.Offset = Math.Clamp(newCaretOffset, 0, document.TextLength);
            e.Handled = true;
        }

        private static void HandleEditorTab(TextEditor editor, KeyEventArgs e)
        {
            bool outdent = (Keyboard.Modifiers & ModifierKeys.Shift) != 0;
            int caretOffset = editor.TextArea.Caret.Offset;
            int selectionStart = editor.SelectionStart;
            int selectionLength = editor.SelectionLength;
            var document = editor.Document;

            if (selectionLength == 0)
            {
                if (outdent)
                {
                    var line = document.GetLineByOffset(caretOffset);
                    int removeCount = 0;

                    while (removeCount < 4 &&
                           line.Offset + removeCount < line.EndOffset &&
                           document.GetCharAt(line.Offset + removeCount) == ' ')
                        removeCount++;

                    if (removeCount == 0 &&
                        line.Offset < line.EndOffset &&
                        document.GetCharAt(line.Offset) == '\t')
                        removeCount = 1;

                    if (removeCount > 0)
                    {
                        document.Remove(line.Offset, removeCount);
                        caretOffset = Math.Max(line.Offset, caretOffset - removeCount);
                    }
                }
                else
                {
                    document.Insert(caretOffset, "    ");
                    caretOffset += 4;
                }
            }
            else
            {
                int selectionEnd = selectionStart + selectionLength;
                var firstLine = document.GetLineByOffset(selectionStart);
                var lastLine = document.GetLineByOffset(selectionEnd);

                if (lastLine.LineNumber > firstLine.LineNumber &&
                    selectionEnd == lastLine.Offset)
                    lastLine = document.GetLineByNumber(lastLine.LineNumber - 1);

                List<(int Offset, int RemoveCount)> edits = [];
                for (int lineNumber = firstLine.LineNumber;
                     lineNumber <= lastLine.LineNumber;
                     lineNumber++)
                {
                    var line = document.GetLineByNumber(lineNumber);
                    int removeCount = 0;

                    if (outdent)
                    {
                        while (removeCount < 4 &&
                               line.Offset + removeCount < line.EndOffset &&
                               document.GetCharAt(line.Offset + removeCount) == ' ')
                            removeCount++;

                        if (removeCount == 0 &&
                            line.Offset < line.EndOffset &&
                            document.GetCharAt(line.Offset) == '\t')
                            removeCount = 1;
                    }

                    edits.Add((line.Offset, removeCount));
                }

                foreach (var (Offset, RemoveCount) in edits)
                {
                    if (Offset <= caretOffset)
                        caretOffset += outdent ? -RemoveCount : 4;
                }

                foreach (var (Offset, RemoveCount) in edits.AsEnumerable().Reverse())
                {
                    if (outdent)
                    {
                        if (RemoveCount > 0)
                            document.Remove(Offset, RemoveCount);
                    }
                    else
                    {
                        document.Insert(Offset, "    ");
                    }
                }
            }

            editor.TextArea.ClearSelection();
            editor.TextArea.Caret.Offset =
                Math.Clamp(caretOffset, 0, document.TextLength);
            e.Handled = true;
        }

        private void CloseTab(TabItem tab)
        {
            if (tab.Tag is Document document)
            {
                if (!ConfirmDocumentClose(document))
                    return;

                if (_clangdServer != null && IsCppSource(document.FilePath))
                    _ = _clangdServer.CloseDocumentAsync(document.FilePath);
                _documentManager.CloseDocument(document);
            }

            EditorTabs.Items.Remove(tab);
            UpdateEditorStatus();
        }

        private async Task ShowCompletionAsync(
            TextEditor editor,
            bool automatic = false,
            string triggerCharacter = "")
        {
            if (_clangdServer == null ||
                EditorTabs.SelectedItem is not TabItem selectedTab ||
                selectedTab.Content != editor ||
                selectedTab.Tag is not Document document ||
                !IsCppSource(document.FilePath))
                return;

            int requestVersion = Interlocked.Increment(ref _completionRequestVersion);

            if (automatic)
            {
                // Avoid sending a request for every keystroke while the user is typing quickly.
                await Task.Delay(220);
                if (requestVersion != Volatile.Read(ref _completionRequestVersion))
                    return;
            }

            int caretOffset = editor.TextArea.Caret.Offset;
            if (caretOffset < 0 || caretOffset > editor.Document.TextLength)
                return;

            var line = editor.Document.GetLineByOffset(caretOffset);
            int character = caretOffset - line.Offset;

            JsonElement response;
            try
            {
                response = await _clangdServer.RequestCompletionAsync(
                    document.FilePath,
                    line.LineNumber - 1,
                    character,
                    triggerCharacter);
            }
            catch (Exception ex)
            {
                System.Diagnostics.Debug.WriteLine("clangd completion failed: " + ex.Message);
                return;
            }

            if (requestVersion != Volatile.Read(ref _completionRequestVersion) ||
                !ReferenceEquals(ActiveEditor, editor) ||
                editor.TextArea.Caret.Offset != caretOffset)
                return;

            JsonElement items = response;
            if (response.ValueKind == JsonValueKind.Object &&
                response.TryGetProperty("items", out JsonElement completionItems))
                items = completionItems;

            if (items.ValueKind != JsonValueKind.Array || items.GetArrayLength() == 0)
                return;

            List<ClangdCompletionData> suggestions = [];
            foreach (JsonElement item in items.EnumerateArray())
            {
                if (!item.TryGetProperty("label", out JsonElement labelElement))
                    continue;

                string label = labelElement.GetString() ?? "";
                if (string.IsNullOrWhiteSpace(label))
                    continue;

                string insertText = item.TryGetProperty("insertText", out JsonElement insertElement)
                    ? insertElement.GetString() ?? label
                    : label;

                string detail = item.TryGetProperty("detail", out JsonElement detailElement)
                    ? detailElement.GetString() ?? ""
                    : "";

                string documentation = "";
                if (item.TryGetProperty("documentation", out JsonElement documentationElement))
                {
                    if (documentationElement.ValueKind == JsonValueKind.String)
                        documentation = documentationElement.GetString() ?? "";
                    else if (documentationElement.ValueKind == JsonValueKind.Object &&
                             documentationElement.TryGetProperty("value", out JsonElement valueElement))
                        documentation = valueElement.GetString() ?? "";
                }

                string description = string.Join(
                    Environment.NewLine + Environment.NewLine,
                    new[] { detail, documentation }.Where(value => !string.IsNullOrWhiteSpace(value)));

                suggestions.Add(new ClangdCompletionData(label, insertText, description));
                if (suggestions.Count >= 100)
                    break;
            }

            if (suggestions.Count == 0)
                return;

            int startOffset = caretOffset;
            while (startOffset > 0)
            {
                char previous = editor.Document.GetCharAt(startOffset - 1);
                if (!char.IsLetterOrDigit(previous) && previous != '_')
                    break;
                startOffset--;
            }

            _completionWindow?.Close();
            CompletionWindow window = new(editor.TextArea)
            {
                StartOffset = startOffset
            };

            foreach (ClangdCompletionData suggestion in suggestions)
                window.CompletionList.CompletionData.Add(suggestion);

            // Visual Studio-inspired completion surface. Keep the editor as the
            // keyboard-focus owner; AvalonEdit's completion window is non-activating.
            window.Width = 700;
            window.MinWidth = 560;
            window.MaxHeight = 440;
            window.MinHeight = 190;
            window.Background = new SolidColorBrush(Color.FromRgb(37, 37, 38));

            ListBox completionListBox = window.CompletionList.ListBox;
            completionListBox.MinHeight = 180;
            completionListBox.MinWidth = 320;
            completionListBox.Focusable = false;
            completionListBox.Background = new SolidColorBrush(Color.FromRgb(37, 37, 38));
            completionListBox.Foreground = new SolidColorBrush(Color.FromRgb(212, 212, 212));
            ScrollViewer.SetPanningMode(completionListBox, PanningMode.Both);

            // Touch-sized rows and VS-like selection/hover colors.
            Style itemStyle = new(typeof(ListBoxItem));
            itemStyle.Setters.Add(new Setter(FrameworkElement.MinHeightProperty, 42.0));
            itemStyle.Setters.Add(new Setter(Control.PaddingProperty, new Thickness(10, 7, 10, 7)));
            itemStyle.Setters.Add(new Setter(Control.BackgroundProperty, new SolidColorBrush(Color.FromRgb(37, 37, 38))));
            itemStyle.Setters.Add(new Setter(Control.ForegroundProperty, new SolidColorBrush(Color.FromRgb(212, 212, 212))));
            itemStyle.Setters.Add(new Setter(Control.BorderThicknessProperty, new Thickness(0)));
            itemStyle.Setters.Add(new Setter(Control.HorizontalContentAlignmentProperty, HorizontalAlignment.Stretch));

            Trigger hoverTrigger = new() { Property = ListBoxItem.IsMouseOverProperty, Value = true };
            hoverTrigger.Setters.Add(new Setter(Control.BackgroundProperty, new SolidColorBrush(Color.FromRgb(45, 45, 48))));
            itemStyle.Triggers.Add(hoverTrigger);

            Trigger selectedTrigger = new() { Property = ListBoxItem.IsSelectedProperty, Value = true };
            selectedTrigger.Setters.Add(new Setter(Control.BackgroundProperty, new SolidColorBrush(Color.FromRgb(9, 71, 113))));
            selectedTrigger.Setters.Add(new Setter(Control.ForegroundProperty, Brushes.White));
            itemStyle.Triggers.Add(selectedTrigger);
            completionListBox.ItemContainerStyle = itemStyle;

            TextBlock summaryHeading = new()
            {
                Text = "QUICK INFO",
                FontSize = 10,
                FontWeight = FontWeights.SemiBold,
                Foreground = new SolidColorBrush(Color.FromRgb(156, 156, 156)),
                Margin = new Thickness(0, 0, 0, 10)
            };
            TextBlock summaryText = new()
            {
                Text = "Select a suggestion to view its documentation.",
                TextWrapping = TextWrapping.Wrap,
                Foreground = new SolidColorBrush(Color.FromRgb(212, 212, 212)),
                FontSize = 12,
                LineHeight = 18
            };
            ScrollViewer summaryScroll = new()
            {
                Content = summaryText,
                VerticalScrollBarVisibility = ScrollBarVisibility.Auto,
                HorizontalScrollBarVisibility = ScrollBarVisibility.Disabled
            };
            DockPanel summaryPanel = new()
            {
                LastChildFill = true,
                Margin = new Thickness(14),
                Children = { summaryHeading, summaryScroll }
            };
            DockPanel.SetDock(summaryHeading, Dock.Top);

            Border summaryBorder = new()
            {
                Background = new SolidColorBrush(Color.FromRgb(30, 30, 30)),
                BorderBrush = new SolidColorBrush(Color.FromRgb(69, 69, 69)),
                BorderThickness = new Thickness(1, 0, 0, 0),
                Child = summaryPanel
            };

            Grid completionLayout = new()
            {
                Background = new SolidColorBrush(Color.FromRgb(37, 37, 38))
            };
            completionLayout.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1.15, GridUnitType.Star) });
            completionLayout.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });

            // Detach the native completion control from Window.Content before
            // reparenting it into the two-column layout.
            window.Content = null;
            Grid.SetColumn(window.CompletionList, 0);
            Grid.SetColumn(summaryBorder, 1);
            completionLayout.Children.Add(window.CompletionList);
            completionLayout.Children.Add(summaryBorder);
            window.Content = completionLayout;

            void UpdateCompletionSummary()
            {
                summaryText.Text = window.CompletionList.SelectedItem is ClangdCompletionData selected
                    ? selected.Summary
                    : "Select a suggestion to view its documentation.";
            }
            window.CompletionList.SelectionChanged += (_, _) => UpdateCompletionSummary();

            // The editor keeps keyboard focus. Its PreviewKeyDown handler routes
            // navigation keys into this list, matching Visual Studio's behavior.
            window.CompletionList.SelectedItem = suggestions[0];
            completionListBox.SelectedIndex = 0;
            completionListBox.ScrollIntoView(completionListBox.SelectedItem);

            UpdateCompletionSummary();
            _completionWindow = window;
            window.Closed += (_, _) =>
            {
                if (ReferenceEquals(_completionWindow, window))
                    _completionWindow = null;
            };

            try
            {
                // CompletionWindowBase is deliberately non-activating. Do not call
                // Activate(): it steals focus from the editor and dismisses the
                // Windows touch keyboard.
                window.Show();
            }
            catch (InvalidOperationException ex)
            {
                Debug.WriteLine("Could not open IntelliSense: " + ex.Message);
                window.Close();
            }
        }

        private async Task ShowSignatureHelpAsync(
            TextEditor editor,
            bool automatic = false,
            string triggerCharacter = "")
        {
            if (_clangdServer == null ||
                EditorTabs.SelectedItem is not TabItem selectedTab ||
                selectedTab.Content != editor ||
                selectedTab.Tag is not Document document ||
                !IsCppSource(document.FilePath))
                return;

            int requestVersion = Interlocked.Increment(ref _signatureRequestVersion);

            if (automatic)
            {
                await Task.Delay(80);
                if (requestVersion != Volatile.Read(ref _signatureRequestVersion))
                    return;
            }

            int caretOffset = editor.TextArea.Caret.Offset;
            if (caretOffset < 0 || caretOffset > editor.Document.TextLength)
                return;

            var line = editor.Document.GetLineByOffset(caretOffset);
            int character = caretOffset - line.Offset;

            JsonElement response;
            try
            {
                response = await _clangdServer.RequestSignatureHelpAsync(
                    document.FilePath,
                    line.LineNumber - 1,
                    character);
            }
            catch (Exception ex)
            {
                System.Diagnostics.Debug.WriteLine("clangd signature help failed: " + ex.Message);
                return;
            }

            if (requestVersion != Volatile.Read(ref _signatureRequestVersion) ||
                !ReferenceEquals(ActiveEditor, editor) ||
                editor.TextArea.Caret.Offset != caretOffset)
                return;

            if (response.ValueKind != JsonValueKind.Object ||
                !response.TryGetProperty("signatures", out JsonElement signatures) ||
                signatures.ValueKind != JsonValueKind.Array ||
                signatures.GetArrayLength() == 0)
            {
                _signatureHelpWindow?.Close();
                _signatureHelpWindow = null;
                return;
            }

            int activeSignature = response.TryGetProperty("activeSignature", out JsonElement activeSignatureElement) &&
                                  activeSignatureElement.TryGetInt32(out int signatureIndex)
                ? Math.Clamp(signatureIndex, 0, signatures.GetArrayLength() - 1)
                : 0;

            JsonElement signature = signatures[activeSignature];
            if (!signature.TryGetProperty("label", out JsonElement labelElement))
                return;

            string label = labelElement.GetString() ?? "";
            if (string.IsNullOrWhiteSpace(label))
                return;

            int activeParameter = response.TryGetProperty("activeParameter", out JsonElement activeParameterElement) &&
                                  activeParameterElement.TryGetInt32(out int responseParameter)
                ? responseParameter
                : signature.TryGetProperty("activeParameter", out JsonElement signatureParameterElement) &&
                  signatureParameterElement.TryGetInt32(out int localParameter)
                    ? localParameter
                    : -1;

            JsonElement parameters = signature.TryGetProperty("parameters", out JsonElement parameterArray)
                ? parameterArray
                : default;

            string parameterName = "";
            string parameterDocumentation = "";

            if (parameters.ValueKind == JsonValueKind.Array &&
                activeParameter >= 0 &&
                activeParameter < parameters.GetArrayLength())
            {
                JsonElement parameter = parameters[activeParameter];

                if (parameter.TryGetProperty("label", out JsonElement parameterLabel))
                {
                    if (parameterLabel.ValueKind == JsonValueKind.String)
                    {
                        parameterName = parameterLabel.GetString() ?? "";
                    }
                    else if (parameterLabel.ValueKind == JsonValueKind.Array &&
                             parameterLabel.GetArrayLength() == 2)
                    {
                        int start = parameterLabel[0].GetInt32();
                        int end = parameterLabel[1].GetInt32();
                        if (start >= 0 && end >= start && end <= label.Length)
                            parameterName = label[start..end];
                    }
                }

                if (parameter.TryGetProperty("documentation", out JsonElement parameterDoc))
                    parameterDocumentation = ReadLspDocumentation(parameterDoc);
            }

            string signatureDocumentation = signature.TryGetProperty("documentation", out JsonElement signatureDoc)
                ? ReadLspDocumentation(signatureDoc)
                : "";

            StackPanel content = new()
            {
                Margin = new Thickness(10, 7, 10, 7),
                MaxWidth = 620
            };

            TextBlock signatureText = new()
            {
                TextWrapping = TextWrapping.Wrap,
                FontFamily = new FontFamily("Consolas"),
                FontSize = 13
            };

            AppendSignatureLabel(signatureText, label, parameterName);
            content.Children.Add(signatureText);

            if (!string.IsNullOrWhiteSpace(parameterName))
            {
                TextBlock parameterText = new()
                {
                    Margin = new Thickness(0, 5, 0, 0),
                    TextWrapping = TextWrapping.Wrap,
                    FontWeight = FontWeights.SemiBold,
                    Text = "Parameter: " + parameterName
                };
                content.Children.Add(parameterText);
            }

            string documentation = !string.IsNullOrWhiteSpace(parameterDocumentation)
                ? parameterDocumentation
                : signatureDocumentation;

            if (!string.IsNullOrWhiteSpace(documentation))
            {
                content.Children.Add(new TextBlock
                {
                    Margin = new Thickness(0, 5, 0, 0),
                    Text = documentation,
                    TextWrapping = TextWrapping.Wrap,
                    MaxWidth = 600
                });
            }

            if (signatures.GetArrayLength() > 1)
            {
                content.Children.Add(new TextBlock
                {
                    Margin = new Thickness(0, 5, 0, 0),
                    Opacity = 0.7,
                    FontSize = 11,
                    Text = $"Overload {activeSignature + 1} of {signatures.GetArrayLength()}"
                });
            }

            _signatureHelpWindow?.Close();
            InsightWindow window = new(editor.TextArea)
            {
                StartOffset = caretOffset,
                Content = content,
                CloseAutomatically = false
            };

            _signatureHelpWindow = window;
            window.Closed += (_, _) =>
            {
                if (ReferenceEquals(_signatureHelpWindow, window))
                    _signatureHelpWindow = null;
            };
            window.Show();
        }

        private static string ReadLspDocumentation(JsonElement documentation)
        {
            if (documentation.ValueKind == JsonValueKind.String)
                return documentation.GetString() ?? "";

            if (documentation.ValueKind == JsonValueKind.Object &&
                documentation.TryGetProperty("value", out JsonElement value))
                return value.GetString() ?? "";

            return "";
        }

        private static void AppendSignatureLabel(
            TextBlock target,
            string label,
            string activeParameter)
        {
            if (string.IsNullOrEmpty(activeParameter))
            {
                target.Text = label;
                return;
            }

            int parameterStart = label.IndexOf(activeParameter, StringComparison.Ordinal);
            if (parameterStart < 0)
            {
                target.Text = label;
                return;
            }

            if (parameterStart > 0)
                target.Inlines.Add(new System.Windows.Documents.Run(label[..parameterStart]));

            target.Inlines.Add(new System.Windows.Documents.Bold(
                new System.Windows.Documents.Run(activeParameter)));

            int parameterEnd = parameterStart + activeParameter.Length;
            if (parameterEnd < label.Length)
                target.Inlines.Add(new System.Windows.Documents.Run(label[parameterEnd..]));
        }

        private void ShowIntelliSenseClick(object sender, RoutedEventArgs e)
        {
            if (ActiveEditor is TextEditor editor)
                _ = ShowCompletionAsync(editor);
        }

    }
}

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
    public sealed class DiagnosticEntry
    {
        public string Type { get; }
        public string Icon { get; }
        public Brush IconBrush { get; }
        public string Location { get; }
        public string Issue { get; }
        public string FilePath { get; }
        public int Line { get; }
        public int Column { get; }

        public DiagnosticEntry(string type, string filePath, int line, int column, string issue)
        {
            Type = type;
            FilePath = filePath;
            Line = line;
            Column = column;
            Issue = issue;
            Location = string.IsNullOrWhiteSpace(filePath)
                ? "Build"
                : line > 0
                    ? $"{Path.GetFileName(filePath)}:{line}:{Math.Max(column, 1)}"
                    : Path.GetFileName(filePath);
            (Icon, IconBrush) = type switch
            {
                "Error" => ("X", Brushes.IndianRed),
                "Warning" => ("!", Brushes.Goldenrod),
                "Hint" => ("?", Brushes.LightGray),
                _ => ("i", Brushes.DeepSkyBlue)
            };
        }
    }

    /// <summary>
    /// Interaction logic for MainWindow.xaml
    /// </summary>
    public partial class MainWindow : Window
    {
        private FrameworkProject? CurrentProject; // currently loaded project
        private string? CurrentProjectPath; // obvious lol

        private readonly DocMgr _documentManager = new();

        private readonly ToolchainManager _toolchainManager = new();

        private ICodeAnalyzer? _codeAnalyzer;
        private ClangdLanguageServer? _clangdServer;
        private readonly SemaphoreSlim _clangdLifecycleLock = new(1, 1);

        private readonly ObservableCollection<DiagnosticEntry> _diagnosticEntries = [];
        private readonly List<DiagnosticEntry> _compilerDiagnostics = [];
        private readonly SemaphoreSlim _analysisLock = new(1, 1);
        private bool _hierarchyRefreshPending;

        private readonly Dictionary<string, List<DiagnosticEntry>> _clangdDiagnostics =
            new(StringComparer.OrdinalIgnoreCase);

        private readonly Dictionary<string, List<Symbol>> _fileSymbols =
            new(StringComparer.OrdinalIgnoreCase);

        private CompletionWindow? _completionWindow;
        private int _completionRequestVersion;

        private InsightWindow? _signatureHelpWindow;
        private int _signatureRequestVersion;

        private double _editorFontSize = 14;
        private readonly Dictionary<int, Point> _editorTouchPoints = [];
        private double _pinchStartDistance;
        private double _pinchStartFontSize;

        //private static readonly IHighlightingDefinition VisualStudioCppHighlighting =
        //    CreateVisualStudioCppHighlighting();

        private static IHighlightingDefinition CreateVisualStudioCppHighlighting()
        {
            const string definition = """
                <SyntaxDefinition name="Visual Studio C++" extensions=".cpp;.cc;.cxx;.h;.hpp;.hxx" xmlns="http://icsharpcode.net/sharpdevelop/syntaxdefinition/2008">
                    <Color name="Default" foreground="#D4D4D4" />
                    <Color name="Keyword" foreground="#569CD6" fontWeight="bold" />
                    <Color name="Type" foreground="#4EC9B0" />
                    <Color name="String" foreground="#CE9178" />
                    <Color name="Character" foreground="#D7BA7D" />
                    <Color name="Comment" foreground="#6A9955" />
                    <Color name="Number" foreground="#B5CEA8" />
                    <Color name="Preprocessor" foreground="#C586C0" />
                    <Color name="Method" foreground="#DCDCAA" />
                    <Color name="Macro" foreground="#9B9B9B" />
                    <RuleSet>
                        <Span color="Comment" begin="//" />
                        <Span color="Comment" begin="/\\*" end="\\*/" />
                        <Span color="String" begin="&quot;" end="&quot;" />
                        <Span color="Character" begin="&apos;" end="&apos;" />
                        <Rule color="Preprocessor">^\\s*#\\s*[a-zA-Z_][a-zA-Z0-9_]*</Rule>
                        <Rule color="Number">\\b(0[xX][0-9a-fA-F]+|0[bB][01]+|[0-9]+(\\.[0-9]*)?([eE][+-]?[0-9]+)?)[uUlLfF]*\\b</Rule>
                        <Rule color="Keyword">\\b(alignas|alignof|asm|auto|bool|break|case|catch|char|char8_t|char16_t|char32_t|class|const|constexpr|consteval|constinit|continue|decltype|default|delete|do|double|else|enum|explicit|export|extern|false|float|for|friend|goto|if|inline|int|long|mutable|namespace|new|noexcept|nullptr|operator|private|protected|public|register|reinterpret_cast|return|short|signed|sizeof|static|static_assert|static_cast|struct|switch|template|this|thread_local|throw|true|try|typedef|typeid|typename|union|unsigned|using|virtual|void|volatile|wchar_t|while|override|final|concept|requires|co_await|co_return|co_yield)\\b</Rule>
                        <Rule color="Type">\\b(size_t|int8_t|int16_t|int32_t|int64_t|uint8_t|uint16_t|uint32_t|uint64_t|string|string_view|vector|array|span|optional|unique_ptr|shared_ptr)\\b</Rule>
                        <Rule color="Method">\\b[A-Za-z_][A-Za-z0-9_]*(?=\\s*\\()</Rule>
                        <Rule color="Macro">\\b[A-Z_][A-Z0-9_]{2,}\\b</Rule>
                    </RuleSet>
                </SyntaxDefinition>
                """;

            using StringReader stringReader = new(definition);
            using XmlReader xmlReader = XmlReader.Create(stringReader);
            XshdSyntaxDefinition xshd = HighlightingLoader.LoadXshd(xmlReader);
            return HighlightingLoader.Load(xshd, HighlightingManager.Instance);
        }

        private static readonly string SettingsDirectory = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "WinOS-Editor");
        private static readonly string SettingsPath = Path.Combine(SettingsDirectory, "settings.json");
        private string _lastSearchText = "";

        public MainWindow()
        {
            InitializeComponent();
            DiagnosticsGrid.ItemsSource = _diagnosticEntries;
            LoadEditorSettings();

            _toolchainManager.DetectLLVM();

            if (_toolchainManager.IsAvailable && _toolchainManager.LLVMPath is string llvmPath)
                _codeAnalyzer = new ClangCodeAnalyzer(llvmPath);

            if (App.FilePath != string.Empty)
                OpenProject(App.FilePath);
        }

        // Props set;
        public void FrameworkNameSet(string content)
        {
            CurrentProject?.Name = content;
        }

        public void FrameworkVersionSet(string content)
        {
            CurrentProject?.Version = content;
        }

        public void FrameworkDescriptionSet(string content)
        {
            CurrentProject?.Description = content;
        }

        /// <summary>
        /// Shhows the Framework metadata window.
        /// </summary>
        /// <param name="sender">sender</param>
        /// <param name="e">eventargs</param>
        private void ShowFrameworkMetadata(object sender, RoutedEventArgs? e)
        {
            FMeta window = new() { Owner = this };

            if (CurrentProject != null)
            {
                window.FrameworkNameSet(CurrentProject.Name);
                window.FrameworkVersionSet(CurrentProject.Version);
                window.FrameworkDescriptionSet(CurrentProject.Description);
            }

            window.ShowDialog();
        }

        private bool PrepareForProjectSwitch()
        {
            if (CurrentProject == null)
                return true;

            foreach (TabItem tab in EditorTabs.Items
                         .Cast<TabItem>().ToList())
            {
                if (tab.Tag is Document document)
                {
                    if (!ConfirmDocumentClose(document))
                        return false;
                }
            }

            if (!SaveProject())
                return false;

            // Return to the welcome screen when no project is open.
            Intro.Visibility = Visibility.Visible;

            // Clear the previous project's workspace
            EditorTabs.Items.Clear();
            _documentManager.Clear();
            ProjectTree.Items.Clear();
            FWTree.Items.Clear();
            _fileSymbols.Clear();
            _clangdDiagnostics.Clear();
            _compilerDiagnostics.Clear();
            _diagnosticEntries.Clear();
            _hierarchyRefreshPending = false;
            RebuildDiagnosticsList();

            return true;
        }

        /// <summary>
        /// Creates a new project.
        /// </summary>
        /// <param name="sender">sender</param>
        /// <param name="e">eventargs</param>

        private void NewProject(object? sender, RoutedEventArgs? e)
        {
            // Safely close the previous project
            if (!PrepareForProjectSwitch()) return;

            // Create and save the new project
            CurrentProject = new FrameworkProject();
            CurrentProjectPath = string.Empty;

            if (!SaveProject())
            {
                CurrentProject = null;
                CurrentProjectPath = null;
                return;
            }

            // Generate demo.cpp from the template
            string projectDirectory =
                Path.GetDirectoryName(CurrentProjectPath)!;

            string templatePath =
                Path.Combine(AppContext.BaseDirectory,
                             "Templates", "demo.cpp");

            string demoPath =
                Path.Combine(projectDirectory, "demo.cpp");

            try
            {
                File.Copy(templatePath, demoPath);

                CurrentProject.SourceFiles.Add("demo.cpp");

                Intro.Visibility = Visibility.Collapsed;

                RefreshProjectTree();
                OpenDocumentInEditor(demoPath);

                SaveProject();
            }
            catch (Exception ex)
            {
                MessageBox.Show(
                    $"Failed to create starter source file:\n{ex.Message}",
                    "New Project",
                    MessageBoxButton.OK,
                    MessageBoxImage.Error);
            }

            _ = RestartClangdForProjectAsync();
            ShowFrameworkMetadata(this, null);
        }

        /// <summary>
        /// Opens a project from path (file picker)
        /// </summary>
        /// <param name="sender">sender</param>
        /// <param name="e">eventargs</param>
        // overload 1 : OG
        public void OpenProject(string projectPath)
        {
            string path;

            if (projectPath != string.Empty)
            {
                path = projectPath;
            }
            else
            {
                // setup file picker
                OpenFileDialog openFileDialog = new()
                {
                    Title = "Open WinOS Framework Project",
                    Filter = "WinDroid Framework Project (*.wdfp)|*.wdfp",
                    DefaultExt = ".wdfp",
                    AddExtension = true,
                };

                // open window and return if closed without picking
                if (openFileDialog.ShowDialog(this) == false) return;
                else if (openFileDialog.FileName == string.Empty) // return if empty path
                {
                    MessageBox.Show("Path cannot be empty!", "Error", MessageBoxButton.OK, MessageBoxImage.Error);
                    return;
                }

                path = openFileDialog.FileName;
            }

            if (!PrepareForProjectSwitch()) return;

            // temporary, so the current project wont get pre cooked
            FrameworkProject? tmp = ProjectManager.Load(path);
            if (tmp != null)
            {
                Intro.Visibility = Visibility.Collapsed;

                // write current project and its path
                CurrentProjectPath = path;
                CurrentProject = tmp;
                _ = AnalyzeProjectAsync();

                // rebuild project hierarchy
                RefreshProjectTree();

                // restore previously open documents
                string projectDirectory = Path.GetDirectoryName(CurrentProjectPath)!;

                foreach (string relativePath in CurrentProject.OpenDocuments)
                {
                    string fullPath = Path.GetFullPath(
                        Path.Combine(projectDirectory, relativePath)
                    );

                    if (File.Exists(fullPath))
                        OpenDocumentInEditor(fullPath);
                }

                // Start clangd after restoring the project's open documents.
                _ = RestartClangdForProjectAsync();

                // restore previously active document
                if (!string.IsNullOrEmpty(CurrentProject.ActiveDocumentPath))
                {
                    string activePath = Path.GetFullPath(
                        Path.Combine(projectDirectory, CurrentProject.ActiveDocumentPath)
                    );

                    foreach (TabItem tab in EditorTabs.Items)
                    {
                        if (tab.Tag is Document document &&
                            Path.GetFullPath(document.FilePath) == activePath)
                        {
                            EditorTabs.SelectedItem = tab;
                            break;
                        }
                    }
                }
            }
        }

        // overload 2 : for button
        private void OpenProject(object? sender, RoutedEventArgs e)
        {
            OpenProject(string.Empty);
        }

        /// <summary>
        /// Saves the project. Opens file picker if necessary.
        /// </summary>
        /// <param name="sender">sender</param>
        /// <param name="e">eventargs</param>
        // overload 1 : returns bool
        private bool SaveProject()
        {
            // js save to existing if path is already there
            if (!string.IsNullOrEmpty(CurrentProjectPath) && CurrentProject != null)
            {
                UpdateWorkspaceState();
                return ProjectManager.Save(CurrentProject, CurrentProjectPath);
            }
            // else if no path but project is present
            else
            {
                {
                    // setup file picker
                    SaveFileDialog saveFileDialog = new()
                    {
                        Title = "Save WinOS Framework Project",
                        Filter = "WinDroid Framework Project (*.wdfp)|*.wdfp",
                        DefaultExt = ".wdfp",
                        AddExtension = true,
                    };

                    // open window and return if closed without picking
                    if (saveFileDialog.ShowDialog(this) == false) return false;
                    else if (saveFileDialog.FileName == string.Empty) // return if empty path
                    {
                        MessageBox.Show("Path cannot be empty!", "Error", MessageBoxButton.OK, MessageBoxImage.Error);
                        return false;
                    }

                    UpdateWorkspaceState();

                    if (CurrentProject == null) return false;

                    if (ProjectManager.Save(CurrentProject, saveFileDialog.FileName))
                    {
                        CurrentProjectPath = saveFileDialog.FileName;
                        return true;
                    }

                    return false;
                }
            }
        }

        // overload 2 : returns nothing, for button
        private void SaveProject(object? sender, RoutedEventArgs? e) { SaveProject(); }

        private void Exit(object sender, RoutedEventArgs? e)
        {
            Application.Current.Shutdown();
        }

        private void SaveplusExit(object sender, RoutedEventArgs e)
        {
            try
            {
                _documentManager.SaveAllDocuments();

                foreach (TabItem tab in EditorTabs.Items)
                {
                    if (tab.Tag is Document document)
                        UpdateTabHeader(tab, document);
                }

                if (SaveProject())
                    Exit(this, null);
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message, "Save + Exit Failed",
                    MessageBoxButton.OK, MessageBoxImage.Error);
            }
        }

        // tree double click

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

        private void MainWindowPreviewKeyDown(object sender, KeyEventArgs e)
        {
            bool control = (Keyboard.Modifiers & ModifierKeys.Control) != 0;
            bool shift = (Keyboard.Modifiers & ModifierKeys.Shift) != 0;

            if (control && shift && e.Key == Key.Space)
            {
                if (ActiveEditor is TextEditor signatureEditor)
                    _ = ShowSignatureHelpAsync(signatureEditor);
                e.Handled = true;
                return;
            }

            if (control && e.Key == Key.Space)
            {
                if (ActiveEditor is TextEditor completionEditor)
                    _ = ShowCompletionAsync(completionEditor);
                e.Handled = true;
                return;
            }

            if (!control)
                return;

            if (e.Key == Key.S)
            {
                if (shift)
                    SaveAllDocumentsToolbarClick(this, new RoutedEventArgs());
                else
                    SaveActiveDocument();

                e.Handled = true;
            }
            else if (e.Key == Key.W)
            {
                CloseActiveTabToolbarClick(this, new RoutedEventArgs());
                e.Handled = true;
            }
            else if (e.Key == Key.Tab && EditorTabs.Items.Count > 1)
            {
                int direction = shift ? -1 : 1;
                int count = EditorTabs.Items.Count;
                int next = (EditorTabs.SelectedIndex + direction + count) % count;
                EditorTabs.SelectedIndex = next;
                e.Handled = true;
            }
            else if (e.Key == Key.F)
            {
                ShowFindDialog(this, new RoutedEventArgs());
                e.Handled = true;
            }
            else if (e.Key == Key.H)
            {
                ShowReplaceDialog(this, new RoutedEventArgs());
                e.Handled = true;
            }
            else if (e.Key == Key.G)
            {
                ShowGoToLineDialog(this, new RoutedEventArgs());
                e.Handled = true;
            }
            else if (e.Key is Key.OemPlus or Key.Add)
            {
                ZoomIn(this, new RoutedEventArgs());
                e.Handled = true;
            }
            else if (e.Key is Key.OemMinus or Key.Subtract)
            {
                ZoomOut(this, new RoutedEventArgs());
                e.Handled = true;
            }
        }

        private void MainWindowClosing(object? sender, System.ComponentModel.CancelEventArgs e)
        {
            foreach (TabItem tab in EditorTabs.Items.Cast<TabItem>().ToList())
            {
                if (tab.Tag is Document document && !ConfirmDocumentClose(document))
                {
                    e.Cancel = true;
                    return;
                }
            }

            if (CurrentProject != null && !SaveProject())
            {
                e.Cancel = true;
                return;
            }

            if (_clangdServer != null)
                _ = _clangdServer.StopAsync();
        }

        private void OpenDocumentInEditor(string filePath)
        {
            Document document = _documentManager.OpenDocument(filePath);

            // Check whether this document already has a tab.
            foreach (TabItem tab in EditorTabs.Items)
            {
                if (tab.Tag == document)
                {
                    EditorTabs.SelectedItem = tab;
                    return;
                }
            }

            // No existing tab: create one.
            CreateEditorTab(document);
        }

        private void SaveActiveDocument()
        {
            if (_documentManager.ActiveDocument is not Document document)
                return;

            try
            {
                _documentManager.SaveDocument(document);

                if (EditorTabs.SelectedItem is TabItem tab)
                    UpdateTabHeader(tab, document);
            }
            catch (Exception ex)
            {
                MessageBox.Show(
                    ex.Message,
                    "Save Failed",
                    MessageBoxButton.OK,
                    MessageBoxImage.Error
                );
            }
        }

        // editor tab delta
        private void EditorTabsSelectionChanged(object sender, SelectionChangedEventArgs e)
        {
            if (EditorTabs.SelectedItem is TabItem tab &&
                tab.Tag is Document document)
            {
                _documentManager.SetActiveDocument(document);
            }

            UpdateEditorStatus();
        }

        // editor toolbar button click functions
        private void SaveActiveDocumentToolbarClick(object sender, RoutedEventArgs e) { SaveActiveDocument(); }

        private void SaveAllDocumentsToolbarClick(object sender, RoutedEventArgs e)
        {
            try
            {
                _documentManager.SaveAllDocuments();

                foreach (TabItem tab in EditorTabs.Items)
                {
                    if (tab.Tag is Document document)
                        UpdateTabHeader(tab, document);
                }
            }
            catch (Exception ex)
            {
                MessageBox.Show(ex.Message, "Save All Failed",
                    MessageBoxButton.OK, MessageBoxImage.Error);
            }
        }

        private void CloseActiveTabToolbarClick(object sender, RoutedEventArgs e)
        {
            if (EditorTabs.SelectedItem is TabItem tab)
                CloseTab(tab);
        }

        private void CloseAllTabsToolbarClick(object sender, RoutedEventArgs e)
        {
            List<TabItem> tabs = [.. EditorTabs.Items.Cast<TabItem>()];

            // Ask about every modified document before removing any tabs.
            foreach (TabItem tab in tabs)
            {
                if (tab.Tag is Document document && !ConfirmDocumentClose(document))
                    return;
            }

            foreach (TabItem tab in tabs)
            {
                if (tab.Tag is Document document)
                {
                    if (_clangdServer != null && IsCppSource(document.FilePath))
                        _ = _clangdServer.CloseDocumentAsync(document.FilePath);

                    _documentManager.CloseDocument(document);
                }

                EditorTabs.Items.Remove(tab);
            }

            UpdateEditorStatus();
        }

        private bool ConfirmDocumentClose(Document document)
        {
            if (!document.IsModified)
                return true;

            MessageBoxResult result = MessageBox.Show(
                $"Save changes to {document.FileName}?",
                "Unsaved Changes",
                MessageBoxButton.YesNoCancel,
                MessageBoxImage.Warning
            );

            if (result == MessageBoxResult.Cancel)
                return false;

            if (result == MessageBoxResult.Yes)
            {
                try
                {
                    _documentManager.SaveDocument(document);

                    TabItem? documentTab = EditorTabs.Items
                        .Cast<TabItem>()
                        .FirstOrDefault(t => t.Tag == document);

                    if (documentTab != null)
                        UpdateTabHeader(documentTab, document);
                }
                catch (Exception ex)
                {
                    MessageBox.Show(ex.Message, "Save Failed",
                        MessageBoxButton.OK, MessageBoxImage.Error);
                    return false;
                }
            }

            return true;
        }

        private void FWSearchTextChanged(object sender, TextChangedEventArgs e)
        {
            RefreshFrameworkTree();
        }

        private void CloseBottomToolWindow(object sender, RoutedEventArgs e)
        {
            BottomToolWindowHost.Visibility = Visibility.Collapsed;
            BottomToolWindowSplitter.Visibility = Visibility.Collapsed;
            WorkspaceGrid.RowDefinitions[1].Height = new GridLength(0);
        }

        private void ShowBottomToolWindow()
        {
            BottomToolWindowHost.Visibility = Visibility.Visible;
            BottomToolWindowSplitter.Visibility = Visibility.Visible;
            WorkspaceGrid.RowDefinitions[1].Height = new GridLength(0.5, GridUnitType.Star);
        }

        private void ShowDiagnosticsToolWindow(object sender, RoutedEventArgs e)
        {
            ShowBottomToolWindow();
            BottomTabs.SelectedItem = DiagnosticsTab;
        }

        private void ShowBuildToolWindow(object sender, RoutedEventArgs e)
        {
            ShowBottomToolWindow();
            BottomTabs.SelectedItem = BuildTab;
        }

        private void UpdateSidePanelsLayout()
        {
            bool anyVisible =
                FWHierarchyPanel.Visibility == Visibility.Visible ||
                ProjectHierarchyPanel.Visibility == Visibility.Visible;

            HierarchyPanelsGrid.Visibility = anyVisible
                ? Visibility.Visible
                : Visibility.Collapsed;

            EditorAreaGrid.ColumnDefinitions[1].Width = anyVisible
                ? new GridLength(0.3, GridUnitType.Star)
                : new GridLength(0);
        }

        private void CloseFWHierarchy(object sender, RoutedEventArgs e)
        {
            FWHierarchyPanel.Visibility = Visibility.Collapsed;
            HierarchyPanelsGrid.RowDefinitions[0].Height = new GridLength(0);
            UpdateSidePanelsLayout();
        }

        private void CloseProjectHierarchy(object sender, RoutedEventArgs e)
        {
            ProjectHierarchyPanel.Visibility = Visibility.Collapsed;
            HierarchyPanelsGrid.RowDefinitions[1].Height = new GridLength(0);
            UpdateSidePanelsLayout();
        }

        private void CloseSidePanels(object sender, RoutedEventArgs e)
        {
            FWHierarchyPanel.Visibility = Visibility.Collapsed;
            ProjectHierarchyPanel.Visibility = Visibility.Collapsed;
            HierarchyPanelsGrid.RowDefinitions[0].Height = new GridLength(0);
            HierarchyPanelsGrid.RowDefinitions[1].Height = new GridLength(0);
            UpdateSidePanelsLayout();
        }

        private void ShowFWHierarchy(object sender, RoutedEventArgs e)
        {
            FWHierarchyPanel.Visibility = Visibility.Visible;
            HierarchyPanelsGrid.RowDefinitions[0].Height = new GridLength(1, GridUnitType.Star);
            UpdateSidePanelsLayout();
        }

        private void ShowProjectHierarchy(object sender, RoutedEventArgs e)
        {
            ProjectHierarchyPanel.Visibility = Visibility.Visible;
            HierarchyPanelsGrid.RowDefinitions[1].Height = new GridLength(1, GridUnitType.Star);
            UpdateSidePanelsLayout();
        }

        private void ProjectSearchTextChanged(object sender, TextChangedEventArgs e)
        {
            RefreshProjectTree();
        }

        private static TreeViewItem? CreateFilteredSymbolTreeItem(
            Symbol symbol, string filter)
        {
            TreeViewItem item = new()
            {
                Foreground = SystemColors.AccentColorLight3Brush,
                Header = $"{symbol.Kind}: {symbol.Name}",
                Tag = symbol,
                ToolTip = string.IsNullOrWhiteSpace(symbol.Summary) ? $"{symbol.Kind}: {symbol.Name}" : symbol.Summary
            };

            bool selfMatches = string.IsNullOrWhiteSpace(filter) ||
                symbol.Name.Contains(filter, StringComparison.OrdinalIgnoreCase) ||
                symbol.Kind.ToString().Contains(filter, StringComparison.OrdinalIgnoreCase);

            foreach (Symbol child in symbol.Children)
            {
                TreeViewItem? childItem = CreateFilteredSymbolTreeItem(child, filter);
                if (childItem != null)
                    item.Items.Add(childItem);
            }

            return selfMatches || item.Items.Count > 0 ? item : null;
        }

        private void RefreshProjectTree()
        {
            ProjectTree.Items.Clear();

            if (CurrentProject == null ||
                string.IsNullOrEmpty(CurrentProjectPath))
                return;

            string projectDirectory = Path.GetDirectoryName(CurrentProjectPath)!;
            string filter = ProjectSearch.Text.Trim();

            foreach (string source in CurrentProject.SourceFiles)
            {
                string fullPath = Path.GetFullPath(
                    Path.Combine(projectDirectory, source));
                string fileName = Path.GetFileName(source);
                bool fileMatches = string.IsNullOrWhiteSpace(filter) ||
                    fileName.Contains(filter, StringComparison.OrdinalIgnoreCase);

                TreeViewItem fileItem = new()
                {
                    Foreground = SystemColors.AccentColorLight3Brush,
                    Header = fileName,
                    Tag = fullPath
                };

                if (_fileSymbols.TryGetValue(fullPath, out List<Symbol>? symbols))
                {
                    foreach (Symbol symbol in symbols)
                    {
                        TreeViewItem? symbolItem = fileMatches
                            ? CreateSymbolTreeItem(symbol)
                            : CreateFilteredSymbolTreeItem(symbol, filter);

                        if (symbolItem != null)
                            fileItem.Items.Add(symbolItem);
                    }
                }

                if (fileMatches || fileItem.Items.Count > 0)
                    ProjectTree.Items.Add(fileItem);
            }
        }

        private void RefreshFrameworkTree()
        {
            FWTree.Items.Clear();

            List<Symbol> mergedSymbols = [];

            foreach (List<Symbol> symbols in _fileSymbols.Values)
                MergeSymbolLists(mergedSymbols, symbols);

            string filter = FWSearch.Text.Trim();
            foreach (Symbol symbol in mergedSymbols)
            {
                TreeViewItem? item = CreateFilteredSymbolTreeItem(symbol, filter);
                if (item != null)
                    FWTree.Items.Add(item);
            }
        }

        private static void MergeSymbolLists(
            List<Symbol> target,
            List<Symbol> incoming)
        {
            foreach (Symbol symbol in incoming)
            {
                bool canMerge =
                    symbol.Name.Length > 0 &&
                    symbol.Kind is
                        SymbolKind.Namespace or
                        SymbolKind.Class or
                        SymbolKind.Struct or
                        SymbolKind.Union or
                        SymbolKind.Enum;

                if (canMerge)
                {
                    Symbol? existing = target.FirstOrDefault(s =>
                        s.Kind == symbol.Kind &&
                        s.Name == symbol.Name);

                    if (existing == null)
                    {
                        target.Add(CloneSymbol(symbol));
                    }
                    else
                    {
                        MergeSymbolLists(existing.Children, symbol.Children);
                    }

                    continue;
                }

                if (IsCallable(symbol))
                {
                    Symbol? existing = target.FirstOrDefault(s =>
                        IsCallable(s) &&
                        SameCallable(s, symbol));

                    if (existing == null)
                    {
                        target.Add(CloneSymbol(symbol));
                    }
                    else
                    {
                        MergeCallable(existing, symbol);
                    }

                    continue;
                }

                target.Add(CloneSymbol(symbol));
            }
        }

        private static bool IsCallable(Symbol symbol)
        {
            return symbol.Kind is
                SymbolKind.Function or
                SymbolKind.Method or
                SymbolKind.Constructor or
                SymbolKind.Destructor;
        }

        private static bool SameCallable(Symbol a, Symbol b)
        {
            if (a.Kind != b.Kind || a.Name != b.Name)
                return false;

            // Mangled names distinguish overloads and method qualifiers.
            if (!string.IsNullOrEmpty(a.MangledName) &&
                !string.IsNullOrEmpty(b.MangledName))
            {
                return a.MangledName == b.MangledName;
            }

            // Use the analyzer's signature when both are available.
            if (!string.IsNullOrEmpty(a.Signature) &&
                !string.IsNullOrEmpty(b.Signature))
            {
                return a.Signature == b.Signature;
            }

            // Fallback: compare parameter types.
            if (a.Parameters.Count != b.Parameters.Count)
                return false;

            for (int i = 0; i < a.Parameters.Count; i++)
            {
                if (a.Parameters[i].Type != b.Parameters[i].Type)
                    return false;
            }

            return true;
        }

        private static void MergeCallable(Symbol existing, Symbol incoming)
        {
            // Keep useful documentation from either declaration.
            if (string.IsNullOrWhiteSpace(existing.Summary))
                existing.Summary = incoming.Summary;

            if (string.IsNullOrWhiteSpace(existing.ReturnType))
                existing.ReturnType = incoming.ReturnType;

            if (string.IsNullOrWhiteSpace(existing.Type))
                existing.Type = incoming.Type;

            // Prefer the definition's location for navigation.
            if (incoming.IsDefinition && !existing.IsDefinition)
            {
                existing.FilePath = incoming.FilePath;
                existing.Line = incoming.Line;
                existing.Column = incoming.Column;
                existing.IsDefinition = true;
            }

            existing.ClangId ??= incoming.ClangId;

            existing.PreviousDeclId ??= incoming.PreviousDeclId;

            existing.MangledName ??= incoming.MangledName;

            existing.Signature ??= incoming.Signature;

            foreach (string id in incoming.ClangIds)
            {
                if (!existing.ClangIds.Contains(id))
                    existing.ClangIds.Add(id);
            }
        }

        private static Symbol CloneSymbol(Symbol source)
        {
            Symbol clone = new()
            {
                Name = source.Name,
                Kind = source.Kind,
                Summary = source.Summary,
                Type = source.Type,
                ReturnType = source.ReturnType,
                FilePath = source.FilePath,
                Line = source.Line,
                Column = source.Column,
                IsDefinition = source.IsDefinition,
                ClangId = source.ClangId,
                PreviousDeclId = source.PreviousDeclId,
                MangledName = source.MangledName,
                Signature = source.Signature,
                Parameters = [.. source.Parameters
                    .Select(p => new SymbolParameter
                    {
                        Name = p.Name,
                        Type = p.Type,
                        DefaultValue = p.DefaultValue
                    })],
                ClangIds = [.. source.ClangIds]
            };

            foreach (Symbol child in source.Children)
            {
                clone.Children.Add(CloneSymbol(child));
            }

            return clone;
        }

        private static TreeViewItem CreateSymbolTreeItem(Symbol symbol)
        {
            TreeViewItem item = new()
            {
                Foreground = SystemColors.AccentColorLight3Brush,
                Header = $"{symbol.Kind}: {symbol.Name}",
                Tag = symbol,
                ToolTip = string.IsNullOrWhiteSpace(symbol.Summary) ? $"{symbol.Kind}: {symbol.Name}" : symbol.Summary
            };

            foreach (Symbol child in symbol.Children)
            {
                item.Items.Add(CreateSymbolTreeItem(child));
            }

            return item;
        }

        // project hierarchy > add
        private void AddExistingSource(object sender, RoutedEventArgs e)
        {
            if (CurrentProject == null || string.IsNullOrEmpty(CurrentProjectPath))
            {
                MessageBox.Show("Open or create a framework project first.");
                return;
            }

            OpenFileDialog dialog = new()
            {
                Title = "Add Existing Source File",
                Filter = "C++ Source Files (*.cpp)|*.cpp|Assembly Files (*.asm)|*.asm|All Files (*.*)|*.*",
                Multiselect = true
            };

            if (dialog.ShowDialog() != true)
                return;

            foreach (string file in dialog.FileNames)
            {
                string projectDirectory = Path.GetDirectoryName(CurrentProjectPath)!;
                string relativePath = Path.GetRelativePath(projectDirectory, file);

                if (!CurrentProject.SourceFiles.Contains(relativePath))
                    CurrentProject.SourceFiles.Add(relativePath);
            }

            RefreshProjectTree();
            _ = AnalyzeProjectAsync();
        }

        private void UpdateWorkspaceState()
        {
            if (CurrentProject == null ||
                string.IsNullOrEmpty(CurrentProjectPath))
                return;

            string projectDirectory =
                Path.GetDirectoryName(CurrentProjectPath)!;

            CurrentProject.OpenDocuments.Clear();

            foreach (TabItem tab in EditorTabs.Items)
            {
                if (tab.Tag is Document document)
                {
                    string relativePath = Path.GetRelativePath(
                        projectDirectory,
                        document.FilePath
                    );

                    CurrentProject.OpenDocuments.Add(relativePath);
                }
            }

            if (EditorTabs.SelectedItem is TabItem activeTab &&
                activeTab.Tag is Document activeDocument)
            {
                CurrentProject.ActiveDocumentPath = Path.GetRelativePath(
                    projectDirectory,
                    activeDocument.FilePath
                );
            }
            else
            {
                CurrentProject.ActiveDocumentPath = null;
            }
        }

        private TextEditor? ActiveEditor =>
            EditorTabs.SelectedItem is TabItem tab ? tab.Content as TextEditor : null;

        private string? PromptForText(string title, string prompt, string initialValue = "")
        {
            Window dialog = new()
            {
                Title = title,
                Owner = this,
                WindowStartupLocation = WindowStartupLocation.CenterOwner,
                SizeToContent = SizeToContent.WidthAndHeight,
                ResizeMode = ResizeMode.NoResize,
                ShowInTaskbar = false
            };
            StackPanel panel = new() { Margin = new Thickness(14), MinWidth = 330 };
            panel.Children.Add(new TextBlock { Text = prompt, Margin = new Thickness(0, 0, 0, 8) });
            TextBox input = new() { Text = initialValue, MinWidth = 300, Margin = new Thickness(0, 0, 0, 12) };
            panel.Children.Add(input);
            StackPanel buttons = new() { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
            Button accept = new() { Content = "OK", MinWidth = 72, IsDefault = true, Margin = new Thickness(0, 0, 8, 0) };
            Button cancel = new() { Content = "Cancel", MinWidth = 72, IsCancel = true };
            accept.Click += (_, _) => dialog.DialogResult = true;
            buttons.Children.Add(accept);
            buttons.Children.Add(cancel);
            panel.Children.Add(buttons);
            dialog.Content = panel;
            dialog.Loaded += (_, _) => { input.Focus(); input.SelectAll(); };
            return dialog.ShowDialog() == true ? input.Text : null;
        }

        private void ShowFindDialog(object sender, RoutedEventArgs e)
        {
            if (ActiveEditor == null) return;
            string? query = PromptForText("Find", "Find:", _lastSearchText);
            if (string.IsNullOrEmpty(query)) return;
            _lastSearchText = query;
            FindNext(query);
        }

        private void FindNext(string query)
        {
            TextEditor? editor = ActiveEditor;
            if (editor == null || string.IsNullOrEmpty(query)) return;
            int start = Math.Min(editor.SelectionStart + editor.SelectionLength, editor.Text.Length);
            int index = editor.Text.IndexOf(query, start, StringComparison.OrdinalIgnoreCase);
            if (index < 0) index = editor.Text.IndexOf(query, 0, StringComparison.OrdinalIgnoreCase);
            if (index < 0)
            {
                MessageBox.Show("Could not find '" + query + "'.", "Find",
                    MessageBoxButton.OK, MessageBoxImage.Information);
                return;
            }
            editor.Focus();
            editor.Select(index, query.Length);
            editor.ScrollToLine(editor.Document.GetLineByOffset(index).LineNumber);
        }

        private void ShowReplaceDialog(object sender, RoutedEventArgs e)
        {
            TextEditor? editor = ActiveEditor;
            if (editor == null) return;
            string? find = PromptForText("Replace", "Find:", _lastSearchText);
            if (string.IsNullOrEmpty(find)) return;
            string? replacement = PromptForText("Replace", "Replace with:", "");
            if (replacement == null) return;
            _lastSearchText = find;
            editor.Text = editor.Text.Replace(find, replacement, StringComparison.OrdinalIgnoreCase);
            editor.Focus();
        }

        private void ShowGoToLineDialog(object sender, RoutedEventArgs e)
        {
            TextEditor? editor = ActiveEditor;
            if (editor == null) return;
            string? value = PromptForText("Go To Line", "Line number:");
            if (!int.TryParse(value, out int requestedLine) || requestedLine < 1) return;
            int line = Math.Clamp(requestedLine - 1, 0, editor.Document.LineCount - 1);
            editor.Focus();
            editor.TextArea.Caret.Offset = editor.Document.GetLineByNumber(line + 1).Offset;
            editor.ScrollToLine(line + 1);
        }

        private void LoadEditorSettings()
        {
            try
            {
                if (!File.Exists(SettingsPath))
                    return;

                using JsonDocument settings = JsonDocument.Parse(File.ReadAllText(SettingsPath));
                if (settings.RootElement.TryGetProperty("editorFontSize", out JsonElement value) &&
                    value.TryGetDouble(out double fontSize))
                {
                    _editorFontSize = Math.Clamp(fontSize, 8, 32);
                }
            }
            catch (Exception ex)
            {
                Debug.WriteLine($"Could not load editor settings: {ex.Message}");
                _editorFontSize = 14;
            }
        }

        private void SaveEditorSettings()
        {
            try
            {
                Directory.CreateDirectory(SettingsDirectory);
                string json = JsonSerializer.Serialize(new { editorFontSize = _editorFontSize },
                    new JsonSerializerOptions { WriteIndented = true });
                File.WriteAllText(SettingsPath, json);
            }
            catch (Exception ex)
            {
                Debug.WriteLine($"Could not save editor settings: {ex.Message}");
            }
        }

        private void ZoomIn(object sender, RoutedEventArgs e)
        {
            _editorFontSize = Math.Min(32, _editorFontSize + 1);
            ApplyEditorZoom();
            SaveEditorSettings();
        }

        private void ZoomOut(object sender, RoutedEventArgs e)
        {
            _editorFontSize = Math.Max(8, _editorFontSize - 1);
            ApplyEditorZoom();
            SaveEditorSettings();
        }

        private void ResetZoom(object sender, RoutedEventArgs e)
        {
            _editorFontSize = 14;
            ApplyEditorZoom();
            SaveEditorSettings();
        }

        private void ApplyEditorZoom()
        {
            foreach (TabItem tab in EditorTabs.Items)
                if (tab.Content is TextEditor editor) editor.FontSize = _editorFontSize;
        }

        private async void CheckForErrorsClick(object sender, RoutedEventArgs e)
        {
            if (CurrentProject == null || string.IsNullOrEmpty(CurrentProjectPath))
            {
                MessageBox.Show("Open a framework project first.");
                return;
            }

            if (!_toolchainManager.IsAvailable)
            {
                MessageBox.Show("LLVM/Clang was not found. Install LLVM and ensure clang++.exe is on PATH.");
                return;
            }

            _diagnosticEntries.Clear();
            _clangdDiagnostics.Clear();
            _compilerDiagnostics.Clear();
            DiagnosticsStatusText.Text = "Checking project sources...";

            string directory = Path.GetDirectoryName(CurrentProjectPath)!;
            foreach (string relative in CurrentProject.SourceFiles)
            {
                if (!IsCppSource(relative))
                    continue;

                string source = Path.GetFullPath(Path.Combine(directory, relative));
                if (!File.Exists(source))
                    continue;

                try
                {
                    var (ExitCode, Output, Errors) = await _toolchainManager.RunClangAsync(source);
                    string output = Errors + Environment.NewLine + Output;
                    foreach (System.Text.RegularExpressions.Match match in
                        System.Text.RegularExpressions.Regex.Matches(
                            output,
                            @"^(.*?):(\d+):(\d+): (fatal error|error|warning|note): (.*)$",
                            System.Text.RegularExpressions.RegexOptions.Multiline))
                    {
                        string type = match.Groups[4].Value switch
                        {
                            "fatal error" or "error" => "Error",
                            "warning" => "Warning",
                            _ => "Info"
                        };

                        _compilerDiagnostics.Add(new DiagnosticEntry(
                            type,
                            match.Groups[1].Value,
                            int.Parse(match.Groups[2].Value),
                            int.Parse(match.Groups[3].Value),
                            match.Groups[5].Value));
                    }

                    if (ExitCode != 0 && !_compilerDiagnostics.Any(d =>
                        string.Equals(d.FilePath, source, StringComparison.OrdinalIgnoreCase)))
                    {
                        _compilerDiagnostics.Add(new DiagnosticEntry(
                            "Error", source, 1, 1,
                            "Clang returned a non-zero exit code without a parsed diagnostic."));
                    }
                }
                catch (Exception ex)
                {
                    _compilerDiagnostics.Add(new DiagnosticEntry(
                        "Error", source, 1, 1, ex.Message));
                }
            }

            RebuildDiagnosticsList();
            if (HasBlockingDiagnostics())
            {
                _hierarchyRefreshPending = true;
            }
            else
            {
                _hierarchyRefreshPending = false;
                await AnalyzeProjectAsync();
            }
        }

        private async void BuildProjectClick(object sender, RoutedEventArgs e)
        {
            if (CurrentProject == null ||
                string.IsNullOrEmpty(CurrentProjectPath))
            {
                MessageBox.Show("Open a framework project first.");
                return;
            }

            if (!_toolchainManager.IsAvailable ||
                string.IsNullOrEmpty(_toolchainManager.LLVMPath))
            {
                MessageBox.Show(
                    "LLVM/Clang was not found. Install LLVM and ensure clang++.exe is available.");
                return;
            }

            BottomTabs.SelectedItem = BuildTab;
            BuildOutput.Clear();
            _compilerDiagnostics.Clear();
            RebuildDiagnosticsList();

            string projectDirectory =
                Path.GetDirectoryName(CurrentProjectPath)!;

            var buildManager = new BuildManager(
                _toolchainManager.LLVMPath);

            try
            {
                bool success = await buildManager.BuildAsync(
                    CurrentProject,
                    projectDirectory,
                    message => Dispatcher.Invoke(() => AppendBuildOutput(message)));

                BuildOutput.AppendText(
                    success
                        ? Environment.NewLine + "Build completed successfully."
                        : Environment.NewLine + "Build failed.");

                if (!success &&
                    !_compilerDiagnostics.Any(d => d.Type == "Error"))
                {
                    _compilerDiagnostics.Add(new DiagnosticEntry(
                        "Error", "", 0, 0,
                        "Build failed. See the Build output for details."));
                }

                RebuildDiagnosticsList();
                if (!success)
                    BottomTabs.SelectedItem = DiagnosticsTab;
            }
            catch (Exception ex)
            {
                string message = "[BUILD ERROR] " + ex.Message;
                BuildOutput.AppendText(Environment.NewLine + message);
                _compilerDiagnostics.Add(new DiagnosticEntry(
                    "Error", "", 0, 0, message));
                RebuildDiagnosticsList();
                BottomTabs.SelectedItem = DiagnosticsTab;
            }
        }

        private async Task TestClangAsync()
        {
            if (!_toolchainManager.IsAvailable)
            {
                MessageBox.Show("LLVM is not available.");
                return;
            }

            if (CurrentProject == null || CurrentProjectPath == null)
            {
                MessageBox.Show("Open a framework project first.");
                return;
            }

            string sourceFile = Path.Combine(CurrentProjectPath, "demo.cpp");

            if (!File.Exists(sourceFile))
            {
                MessageBox.Show("demo.cpp was not found.");
                return;
            }

            var (ExitCode, Output, Errors) = await _toolchainManager.RunClangAsync(sourceFile);

            MessageBox.Show(
                $"Exit code: {ExitCode}\n\n" +
                $"Output:\n{Output}\n\n" +
                $"Errors:\n{Errors}"
            );
        }

        private async Task AnalyzeProjectAsync()
        {
            if (_codeAnalyzer == null || CurrentProject == null ||
                string.IsNullOrEmpty(CurrentProjectPath))
                return;

            if (HasBlockingDiagnostics())
            {
                _hierarchyRefreshPending = true;
                return;
            }

            await _analysisLock.WaitAsync();
            try
            {
                if (HasBlockingDiagnostics())
                {
                    _hierarchyRefreshPending = true;
                    return;
                }

                string? projectDirectory = Path.GetDirectoryName(CurrentProjectPath);
                if (projectDirectory == null)
                    return;

                Dictionary<string, List<Symbol>> analyzedSymbols =
                    new(StringComparer.OrdinalIgnoreCase);

                foreach (string source in CurrentProject.SourceFiles)
                {
                    string extension = Path.GetExtension(source).ToLowerInvariant();
                    if (extension is not (".cpp" or ".cc" or ".cxx"))
                        continue;

                    string fullPath = Path.GetFullPath(
                        Path.Combine(projectDirectory, source));
                    if (!File.Exists(fullPath))
                        continue;

                    try
                    {
                        List<Symbol> symbols =
                            await _codeAnalyzer.AnalyzeFileAsync(fullPath);
                        analyzedSymbols[fullPath] = symbols;
                    }
                    catch (Exception ex)
                    {
                        System.Diagnostics.Debug.WriteLine(
                            $"Analysis failed for {fullPath}: {ex.Message}");
                    }
                }

                if (HasBlockingDiagnostics())
                {
                    _hierarchyRefreshPending = true;
                    return;
                }

                _fileSymbols.Clear();
                foreach (var entry in analyzedSymbols)
                    _fileSymbols[entry.Key] = entry.Value;

                RefreshProjectTree();
                RefreshFrameworkTree();
                _hierarchyRefreshPending = false;
            }
            finally
            {
                _analysisLock.Release();
            }
        }

        private static bool IsCppSource(string filePath)
        {
            return Path.GetExtension(filePath).ToLowerInvariant() is
                ".cpp" or ".cc" or ".cxx" or ".c";
        }

        private async Task RestartClangdForProjectAsync()
        {
            await _clangdLifecycleLock.WaitAsync();
            try
            {
                if (_clangdServer != null)
                {
                    await _clangdServer.StopAsync();
                    _clangdServer = null;
                }

                _clangdDiagnostics.Clear();
                _diagnosticEntries.Clear();
                DiagnosticsStatusText.Text = "Connecting clangd...";

                if (CurrentProject == null || string.IsNullOrEmpty(CurrentProjectPath) ||
                    string.IsNullOrEmpty(_toolchainManager.LLVMPath))
                    return;

                string projectDirectory = Path.GetDirectoryName(CurrentProjectPath)!;
                string clangdPath = Path.Combine(_toolchainManager.LLVMPath, "clangd.exe");
                if (!File.Exists(clangdPath))
                {
                    DiagnosticsStatusText.Text = "clangd.exe was not found in the LLVM bin directory.";
                    return;
                }

                // Keep generated editor configuration outside the project directory.
                string projectKey = Convert.ToHexString(
                    SHA256.HashData(Encoding.UTF8.GetBytes(Path.GetFullPath(projectDirectory))));
                string compileDirectory = Path.Combine(SettingsDirectory, "clangd", projectKey);
                Directory.CreateDirectory(compileDirectory);

                List<object> compileCommands = [];
                foreach (string relativePath in CurrentProject.SourceFiles)
                {
                    if (!IsCppSource(relativePath))
                        continue;

                    string sourcePath = Path.GetFullPath(
                        Path.Combine(projectDirectory, relativePath));

                    if (!File.Exists(sourcePath))
                        continue;

                    List<string> arguments =
                    [
                        Path.Combine(_toolchainManager.LLVMPath, "clang++.exe"),
                        "--target=x86_64-unknown-none-elf",
                        "-std=c++20",
                        "-ffreestanding",
                        "-fPIC",
                        "-fno-builtin",
                        "-fno-stack-protector",
                        "-fno-exceptions",
                        "-fno-rtti",
                        "-fno-threadsafe-statics",
                        "-fno-use-cxa-atexit",
                        "-fno-unwind-tables",
                        "-fno-asynchronous-unwind-tables",
                        "-fvisibility=hidden",
                        "-mno-red-zone",
                        "-Wall",
                        "-Wextra",
                        "-I",
                        projectDirectory,
                        "-fsyntax-only",
                        sourcePath
                    ];

                    compileCommands.Add(new
                    {
                        directory = projectDirectory,
                        file = sourcePath,
                        arguments
                    });
                }

                string databasePath = Path.Combine(compileDirectory, "compile_commands.json");
                await File.WriteAllTextAsync(databasePath,
                    JsonSerializer.Serialize(compileCommands,
                        new JsonSerializerOptions { WriteIndented = true }));

                _clangdServer = await ClangdLanguageServer.StartAsync(
                    clangdPath, projectDirectory, compileDirectory);

                _clangdServer.DiagnosticsReceived += HandleClangdDiagnostics;
                _clangdServer.ServerOutput += message =>
                    Dispatcher.Invoke(() => DiagnosticsStatusText.Text = "clangd: " + message);

                foreach (Document document in _documentManager.Documents)
                {
                    if (IsCppSource(document.FilePath))
                        await _clangdServer.OpenDocumentAsync(document.FilePath, document.Content);
                }

                DiagnosticsStatusText.Text = "clangd language server connected.";
            }
            catch (Exception ex)
            {
                DiagnosticsStatusText.Text = "clangd could not start: " + ex.Message;
                if (_clangdServer != null)
                {
                    await _clangdServer.DisposeAsync();
                    _clangdServer = null;
                }
            }
            finally
            {
                _clangdLifecycleLock.Release();
            }
        }

        private bool HasBlockingDiagnostics()
        {
            return _diagnosticEntries.Any(d => d.Type is "Error" or "Warning");
        }

        private void RebuildDiagnosticsList()
        {
            _diagnosticEntries.Clear();
            foreach (List<DiagnosticEntry> fileEntries in _clangdDiagnostics.Values)
                foreach (DiagnosticEntry entry in fileEntries)
                    _diagnosticEntries.Add(entry);

            foreach (DiagnosticEntry entry in _compilerDiagnostics)
                _diagnosticEntries.Add(entry);

            int errors = _diagnosticEntries.Count(d => d.Type == "Error");
            int warnings = _diagnosticEntries.Count(d => d.Type == "Warning");
            DiagnosticsStatusText.Text =
                $"{errors} error(s), {warnings} warning(s), {_diagnosticEntries.Count} total diagnostic(s).";
        }

        private void AppendBuildOutput(string message)
        {
            BuildOutput.AppendText(message + Environment.NewLine);

            string projectDirectory = !string.IsNullOrEmpty(CurrentProjectPath)
                ? Path.GetDirectoryName(CurrentProjectPath) ?? Environment.CurrentDirectory
                : Environment.CurrentDirectory;

            const string pattern =
                @"^(.*?):(\d+):(\d+): (fatal error|error|warning|note): (.*)$";
            var matches = System.Text.RegularExpressions.Regex.Matches(
                message, pattern,
                System.Text.RegularExpressions.RegexOptions.Multiline);

            foreach (System.Text.RegularExpressions.Match match in matches)
            {
                string path = match.Groups[1].Value.Trim();
                if (!Path.IsPathRooted(path))
                    path = Path.GetFullPath(Path.Combine(projectDirectory, path));

                string type = match.Groups[4].Value switch
                {
                    "fatal error" or "error" => "Error",
                    "warning" => "Warning",
                    _ => "Info"
                };

                _compilerDiagnostics.Add(new DiagnosticEntry(
                    type, path,
                    int.Parse(match.Groups[2].Value),
                    int.Parse(match.Groups[3].Value),
                    match.Groups[5].Value));
            }

            if (message.Contains(": error:", StringComparison.OrdinalIgnoreCase) &&
                matches.Count == 0)
            {
                _compilerDiagnostics.Add(new DiagnosticEntry(
                    "Error", "", 0, 0, message.Trim()));
            }

            RebuildDiagnosticsList();
        }

        private void HandleClangdDiagnostics(string uri, JsonElement diagnostics)
        {
            Dispatcher.Invoke(() =>
            {
                string filePath;
                try
                {
                    filePath = Path.GetFullPath(new Uri(uri).LocalPath);
                }
                catch
                {
                    filePath = uri;
                }

                List<DiagnosticEntry> entries = [];
                if (diagnostics.ValueKind == JsonValueKind.Array)
                {
                    foreach (JsonElement diagnostic in diagnostics.EnumerateArray())
                    {
                        int severity = diagnostic.TryGetProperty("severity", out JsonElement severityValue)
                            ? severityValue.GetInt32()
                            : 3;

                        string type = severity switch
                        {
                            1 => "Error",
                            2 => "Warning",
                            3 => "Info",
                            4 => "Hint",
                            _ => "Info"
                        };

                        int line = 1;
                        int column = 1;
                        if (diagnostic.TryGetProperty("range", out JsonElement range) &&
                            range.TryGetProperty("start", out JsonElement start))
                        {
                            if (start.TryGetProperty("line", out JsonElement lineValue))
                                line = lineValue.GetInt32() + 1;
                            if (start.TryGetProperty("character", out JsonElement columnValue))
                                column = columnValue.GetInt32() + 1;
                        }

                        string message = diagnostic.TryGetProperty("message", out JsonElement messageValue)
                            ? messageValue.GetString() ?? "Unspecified diagnostic."
                            : "Unspecified diagnostic.";

                        entries.Add(new DiagnosticEntry(type, filePath, line, column, message));
                    }
                }

                if (entries.Count == 0)
                    _clangdDiagnostics.Remove(filePath);
                else
                    _clangdDiagnostics[filePath] = entries;

                RebuildDiagnosticsList();

                if (HasBlockingDiagnostics())
                {
                    _hierarchyRefreshPending = true;
                }
                else if (_hierarchyRefreshPending)
                {
                    _hierarchyRefreshPending = false;
                    _ = AnalyzeProjectAsync();
                }
            });
        }

        private void DiagnosticsGridDoubleClick(object sender, MouseButtonEventArgs e)
        {
            if (DiagnosticsGrid.SelectedItem is not DiagnosticEntry diagnostic ||
                string.IsNullOrWhiteSpace(diagnostic.FilePath) ||
                !File.Exists(diagnostic.FilePath))
                return;

            OpenDocumentInEditor(diagnostic.FilePath);
            if (EditorTabs.SelectedItem is not TabItem tab ||
                tab.Content is not TextEditor editor)
                return;

            int line = Math.Clamp(diagnostic.Line, 1, editor.Document.LineCount);
            int column = Math.Max(1, diagnostic.Column);
            int lineStart = editor.Document.GetLineByNumber(line).Offset;
            int lineLength = editor.Document.GetLineByNumber(line).Length;
            editor.Focus();
            editor.TextArea.Caret.Offset = lineStart + Math.Min(column - 1, lineLength);
            editor.ScrollToLine(line);
        }

        private void NavigateToSymbol(Symbol symbol)
        {
            if (string.IsNullOrEmpty(symbol.FilePath) ||
                !File.Exists(symbol.FilePath))
                return;

            OpenDocumentInEditor(symbol.FilePath);

            // Find the editor belonging to the opened document.
            if (EditorTabs.SelectedItem is not TabItem tab ||
                tab.Content is not TextEditor editor)
                return;

            string[] lines = editor.Text.Split('\n');

            int line = Math.Clamp(symbol.Line - 1, 0, lines.Length - 1);
            int column = Math.Clamp(symbol.Column - 1, 0, lines[line].Length);

            int offset = 0;

            for (int i = 0; i < line; i++)
                offset += lines[i].Length + 1;

            offset += column;

            editor.Focus();
            editor.TextArea.Caret.Offset = Math.Min(offset, editor.Text.Length);
            editor.ScrollToLine(line + 1);
        }

        private static void ApplyVisualStudioCppPalette(
    IHighlightingDefinition cpp)
        {
            static SimpleHighlightingBrush Brush(byte r, byte g, byte b)
                => new(Color.FromRgb(r, g, b));

            // Visual Studio Dark palette
            cpp.GetNamedColor("Comment").Foreground =
                Brush(106, 153, 85);       // #6A9955

            cpp.GetNamedColor("Character").Foreground =
                Brush(206, 145, 120);      // #CE9178

            cpp.GetNamedColor("String").Foreground =
                Brush(206, 145, 120);      // #CE9178

            cpp.GetNamedColor("Preprocessor").Foreground =
                Brush(197, 134, 192);      // #C586C0

            cpp.GetNamedColor("Punctuation").Foreground =
                Brush(212, 212, 212);      // #D4D4D4

            cpp.GetNamedColor("MethodName").Foreground =
                Brush(220, 220, 170);      // #DCDCAA

            cpp.GetNamedColor("Digits").Foreground =
                Brush(181, 206, 168);      // #B5CEA8

            cpp.GetNamedColor("Namespace").Foreground =
                Brush(78, 201, 176);       // #4EC9B0

            cpp.GetNamedColor("This").Foreground =
                Brush(86, 156, 214);       // #569CD6

            cpp.GetNamedColor("Operators").Foreground =
                Brush(212, 212, 212);      // #D4D4D4

            // Language keywords
            string[] keywordGroups =
            [
        "CompoundKeywords",
        "Friend",
        "Modifiers",
        "TypeKeywords",
        "BooleanConstants",
        "Keywords",
        "LoopKeywords",
        "JumpKeywords",
        "ExceptionHandling",
        "ControlFlow"
    ];

            foreach (string name in keywordGroups)
            {
                cpp.GetNamedColor(name).Foreground =
                    Brush(86, 156, 214);   // #569CD6
            }

            // Match Visual Studio's generally regular-weight syntax text
            foreach (HighlightingColor color in cpp.NamedHighlightingColors)
            {
                color.FontWeight = null;
            }
        }
    }
}
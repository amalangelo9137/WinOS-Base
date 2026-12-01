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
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

    }
}

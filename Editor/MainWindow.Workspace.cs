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

    }
}

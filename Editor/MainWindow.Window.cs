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

    }
}

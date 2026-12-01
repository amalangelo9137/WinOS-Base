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
    }
}

using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;

namespace WinOS_Editor.Analysis;

/// <summary>
/// Minimal Language Server Protocol client for clangd.
/// Uses the LSP Content-Length framing over clangd's standard input/output.
/// </summary>
public sealed class ClangdLanguageServer : IAsyncDisposable
{
    private readonly Process _process;
    private readonly Stream _input;
    private readonly Stream _output;
    private readonly SemaphoreSlim _writeLock = new(1, 1);
    private readonly ConcurrentDictionary<int, TaskCompletionSource<JsonElement>> _pending = new();
    private readonly CancellationTokenSource _lifetime = new();
    private readonly Task _readerTask;
    private int _nextRequestId;
    private int _documentVersion;
    private bool _initialized;
    private bool _disposed;
    private static readonly string[] stringArray = ["markdown", "plaintext"];

    public event Action<string, JsonElement>? DiagnosticsReceived;

    public event Action<string>? ServerOutput;

    private ClangdLanguageServer(Process process)
    {
        _process = process;
        _input = process.StandardInput.BaseStream;
        _output = process.StandardOutput.BaseStream;
        _readerTask = ReadMessagesAsync(_lifetime.Token);
    }

    public static async Task<ClangdLanguageServer> StartAsync(
        string clangdPath,
        string projectDirectory,
        string compileCommandsDirectory)
    {
        if (!File.Exists(clangdPath))
            throw new FileNotFoundException("clangd.exe was not found.", clangdPath);

        ProcessStartInfo startInfo = new()
        {
            FileName = clangdPath,
            WorkingDirectory = projectDirectory,
            UseShellExecute = false,
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
            CreateNoWindow = true
        };

        startInfo.ArgumentList.Add("--log=error");
        startInfo.ArgumentList.Add("--compile-commands-dir=" + compileCommandsDirectory);

        Process process = new() { StartInfo = startInfo, EnableRaisingEvents = true };
        process.Start();

        ClangdLanguageServer server = new(process);
        _ = Task.Run(async () =>
        {
            try
            {
                string errors = await process.StandardError.ReadToEndAsync();
                if (!string.IsNullOrWhiteSpace(errors))
                    server.ServerOutput?.Invoke(errors.Trim());
            }
            catch (ObjectDisposedException) { }
        });

        try
        {
            await server.InitializeAsync(projectDirectory);
            return server;
        }
        catch
        {
            await server.DisposeAsync();
            throw;
        }
    }

    private async Task InitializeAsync(string projectDirectory)
    {
        JsonElement result = await SendRequestAsync("initialize", new
        {
            processId = Environment.ProcessId,
            rootUri = new Uri(projectDirectory + Path.DirectorySeparatorChar).AbsoluteUri.TrimEnd('/'),
            capabilities = new
            {
                textDocument = new
                {
                    synchronization = new { dynamicRegistration = false, didSave = true },
                    completion = new
                    {
                        completionItem = new
                        {
                            snippetSupport = false,
                            documentationFormat = stringArray
                        },
                        contextSupport = true
                    },
                    hover = new { contentFormat = stringArray },
                    definition = new { },
                    signatureHelp = new { }
                }
            },
            initializationOptions = new { },
            trace = "off"
        });

        _ = result;
        await SendNotificationAsync("initialized", new { });
        _initialized = true;
    }

    public async Task OpenDocumentAsync(string filePath, string text)
    {
        if (!_initialized || _disposed)
            return;

        int version = Interlocked.Increment(ref _documentVersion);
        await SendNotificationAsync("textDocument/didOpen", new
        {
            textDocument = new
            {
                uri = new Uri(Path.GetFullPath(filePath)).AbsoluteUri,
                languageId = Path.GetExtension(filePath).Equals(".c", StringComparison.OrdinalIgnoreCase) ? "c" : "cpp",
                version,
                text
            }
        });
    }

    public async Task ChangeDocumentAsync(string filePath, string text)
    {
        if (!_initialized || _disposed)
            return;

        int version = Interlocked.Increment(ref _documentVersion);
        await SendNotificationAsync("textDocument/didChange", new
        {
            textDocument = new
            {
                uri = new Uri(Path.GetFullPath(filePath)).AbsoluteUri,
                version
            },
            contentChanges = new[] { new { text } }
        });
    }

    public async Task CloseDocumentAsync(string filePath)
    {
        if (!_initialized || _disposed)
            return;

        await SendNotificationAsync("textDocument/didClose", new
        {
            textDocument = new { uri = new Uri(Path.GetFullPath(filePath)).AbsoluteUri }
        });
    }

    public async Task<JsonElement> RequestCompletionAsync(
        string filePath,
        int line,
        int character,
        string triggerCharacter = "")
    {
        if (!_initialized || _disposed)
            return JsonDocument.Parse("null").RootElement.Clone();

        string uri = new Uri(Path.GetFullPath(filePath)).AbsoluteUri;
        Dictionary<string, object> context = new()
        {
            ["triggerKind"] = string.IsNullOrEmpty(triggerCharacter) ? 1 : 2
        };

        if (!string.IsNullOrEmpty(triggerCharacter))
            context["triggerCharacter"] = triggerCharacter;

        return await SendRequestAsync("textDocument/completion", new
        {
            textDocument = new { uri },
            position = new { line, character },
            context
        });
    }

    public async Task<JsonElement> RequestSignatureHelpAsync(
        string filePath,
        int line,
        int character,
        string triggerCharacter = "")
    {
        if (!_initialized || _disposed)
            return JsonDocument.Parse("null").RootElement.Clone();

        string uri = new Uri(Path.GetFullPath(filePath)).AbsoluteUri;
        bool hasTriggerCharacter = !string.IsNullOrEmpty(triggerCharacter);
        return await SendRequestAsync("textDocument/signatureHelp", new
        {
            textDocument = new { uri },
            position = new { line, character },
            context = new
            {
                triggerKind = hasTriggerCharacter ? 2 : 1,
                isRetrigger = hasTriggerCharacter,
                triggerCharacter
            }
        });
    }

    private async Task<JsonElement> SendRequestAsync(string method, object parameters)
    {
        int id = Interlocked.Increment(ref _nextRequestId);
        TaskCompletionSource<JsonElement> completion =
            new(TaskCreationOptions.RunContinuationsAsynchronously);

        if (!_pending.TryAdd(id, completion))
            throw new InvalidOperationException("Could not register the language-server request.");

        try
        {
            await WriteMessageAsync(new
            {
                jsonrpc = "2.0",
                id,
                method,
                @params = parameters
            });

            using CancellationTokenSource timeout =
                CancellationTokenSource.CreateLinkedTokenSource(_lifetime.Token);
            timeout.CancelAfter(TimeSpan.FromSeconds(15));

            using CancellationTokenRegistration registration =
                timeout.Token.Register(() => completion.TrySetCanceled(timeout.Token));

            return await completion.Task;
        }
        finally
        {
            _pending.TryRemove(id, out _);
        }
    }

    private Task SendNotificationAsync(string method, object parameters)
    {
        return WriteMessageAsync(new
        {
            jsonrpc = "2.0",
            method,
            @params = parameters
        });
    }

    private async Task WriteMessageAsync(object message)
    {
        byte[] payload = JsonSerializer.SerializeToUtf8Bytes(message);
        byte[] header = Encoding.ASCII.GetBytes($"Content-Length: {payload.Length}\r\n\r\n");

        await _writeLock.WaitAsync(_lifetime.Token);
        try
        {
            await _input.WriteAsync(header, _lifetime.Token);
            await _input.WriteAsync(payload, _lifetime.Token);
            await _input.FlushAsync(_lifetime.Token);
        }
        finally
        {
            _writeLock.Release();
        }
    }

    private async Task ReadMessagesAsync(CancellationToken cancellationToken)
    {
        try
        {
            while (!cancellationToken.IsCancellationRequested)
            {
                int contentLength = await ReadContentLengthAsync(_output, cancellationToken);
                if (contentLength < 0)
                    break;

                byte[] payload = new byte[contentLength];
                await ReadExactlyAsync(_output, payload, cancellationToken);

                using JsonDocument document = JsonDocument.Parse(payload);
                JsonElement root = document.RootElement;

                if (root.TryGetProperty("id", out JsonElement idElement) &&
                    idElement.TryGetInt32(out int id))
                {
                    if (_pending.TryGetValue(id, out TaskCompletionSource<JsonElement>? completion))
                    {
                        if (root.TryGetProperty("error", out JsonElement error))
                        {
                            string message = error.TryGetProperty("message", out JsonElement errorMessage)
                                ? errorMessage.GetString() ?? "Unknown language-server error."
                                : "Unknown language-server error.";
                            completion.TrySetException(new InvalidOperationException(message));
                        }
                        else if (root.TryGetProperty("result", out JsonElement result))
                        {
                            completion.TrySetResult(result.Clone());
                        }
                        else
                        {
                            completion.TrySetResult(JsonDocument.Parse("null").RootElement.Clone());
                        }
                    }

                    continue;
                }

                if (root.TryGetProperty("method", out JsonElement methodElement) &&
                    methodElement.GetString() == "textDocument/publishDiagnostics" &&
                    root.TryGetProperty("params", out JsonElement parameters) &&
                    parameters.TryGetProperty("uri", out JsonElement uriElement) &&
                    parameters.TryGetProperty("diagnostics", out JsonElement diagnostics))
                {
                    string uri = uriElement.GetString() ?? "";
                    DiagnosticsReceived?.Invoke(uri, diagnostics.Clone());
                }
            }
        }
        catch (OperationCanceledException) { }
        catch (ObjectDisposedException) { }
        catch (IOException) when (cancellationToken.IsCancellationRequested) { }
        catch (Exception ex)
        {
            ServerOutput?.Invoke("clangd communication error: " + ex.Message);
        }
    }

    private static async Task<int> ReadContentLengthAsync(
        Stream stream,
        CancellationToken cancellationToken)
    {
        List<byte> header = [];
        byte[] oneByte = new byte[1];

        while (true)
        {
            int read = await stream.ReadAsync(oneByte, cancellationToken);
            if (read == 0)
                return -1;

            header.Add(oneByte[0]);

            int count = header.Count;
            if (count >= 4 &&
                header[count - 4] == '\r' &&
                header[count - 3] == '\n' &&
                header[count - 2] == '\r' &&
                header[count - 1] == '\n')
                break;

            if (header.Count > 8192)
                throw new InvalidDataException("clangd sent an oversized LSP header.");
        }

        string headerText = Encoding.ASCII.GetString([.. header]);
        foreach (string line in headerText.Split("\r\n", StringSplitOptions.RemoveEmptyEntries))
        {
            if (line.StartsWith("Content-Length:", StringComparison.OrdinalIgnoreCase) &&
                int.TryParse(line["Content-Length:".Length..].Trim(), out int length) &&
                length >= 0)
                return length;
        }

        throw new InvalidDataException("clangd sent an LSP message without Content-Length.");
    }

    private static async Task ReadExactlyAsync(
        Stream stream,
        byte[] buffer,
        CancellationToken cancellationToken)
    {
        int offset = 0;
        while (offset < buffer.Length)
        {
            int read = await stream.ReadAsync(buffer.AsMemory(offset), cancellationToken);
            if (read == 0)
                throw new EndOfStreamException("clangd closed its output stream.");
            offset += read;
        }
    }

    public async Task StopAsync()
    {
        if (_disposed)
            return;

        if (_initialized && !_process.HasExited)
        {
            try
            {
                using CancellationTokenSource timeout = new(TimeSpan.FromSeconds(2));
                await SendRequestAsync("shutdown", new()).WaitAsync(timeout.Token);
                await SendNotificationAsync("exit", new());
            }
            catch { }
        }

        await DisposeAsync();
    }

    public async ValueTask DisposeAsync()
    {
        if (_disposed)
            return;

        _disposed = true;
        _lifetime.Cancel();

        foreach (TaskCompletionSource<JsonElement> pending in _pending.Values)
            pending.TrySetCanceled();

        try
        {
            if (!_process.HasExited)
                _process.Kill(entireProcessTree: true);
        }
        catch { }

        try { await _readerTask; } catch { }

        _process.Dispose();
        _writeLock.Dispose();
        _lifetime.Dispose();
    }
}
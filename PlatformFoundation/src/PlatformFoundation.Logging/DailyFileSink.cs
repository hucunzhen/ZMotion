using System.Text;

namespace PlatformFoundation.Logging;

internal sealed class DailyFileSink : IDisposable
{
    private readonly string _folder;
    private readonly string _extension;
    private readonly long _maxBytes;
    private readonly object _lock = new();
    private DateOnly _currentDate;
    private int _rollIndex;
    private StreamWriter? _writer;
    private string? _currentPath;

    public DailyFileSink(string folder, string extension, int maxFileMb)
    {
        _folder = folder;
        _extension = extension.StartsWith('.') ? extension : "." + extension;
        _maxBytes = Math.Max(1, maxFileMb) * 1024L * 1024L;
        _currentDate = DateOnly.FromDateTime(DateTime.Now);
        Directory.CreateDirectory(_folder);
    }

    public void WriteLine(string line)
    {
        lock (_lock)
        {
            EnsureWriter();
            _writer!.WriteLine(line);
            _writer.Flush();
            TryRollIfOversized();
        }
    }

    private void EnsureWriter()
    {
        var today = DateOnly.FromDateTime(DateTime.Now);
        if (_writer != null && today == _currentDate)
            return;

        _writer?.Dispose();
        _currentDate = today;
        _rollIndex = 0;
        OpenWriterForCurrent();
    }

    private void OpenWriterForCurrent()
    {
        var fileName = _rollIndex == 0
            ? $"{_currentDate:yyyy-MM-dd}{_extension}"
            : $"{_currentDate:yyyy-MM-dd}.{_rollIndex:D3}{_extension}";
        _currentPath = Path.Combine(_folder, fileName);
        var stream = new FileStream(_currentPath, FileMode.OpenOrCreate, FileAccess.Write,
            FileShare.ReadWrite | FileShare.Delete);
        stream.Seek(0, SeekOrigin.End);
        _writer = new StreamWriter(stream, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false)) { AutoFlush = true };
    }

    private void TryRollIfOversized()
    {
        if (_currentPath == null || !File.Exists(_currentPath))
            return;
        var len = new FileInfo(_currentPath).Length;
        if (len < _maxBytes)
            return;
        _writer?.Dispose();
        _rollIndex++;
        OpenWriterForCurrent();
    }

    public void Dispose()
    {
        lock (_lock)
            _writer?.Dispose();
    }
}
$ErrorActionPreference = 'Stop'
$base = $PSScriptRoot
$result = Join-Path $base 'result.txt'

function Log([string]$msg) {
    Add-Content -Path $result -Value ((Get-Date -Format 'HH:mm:ss') + ' ' + $msg) -Encoding UTF8
}

Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class GuestWindow {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int n);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll", CharSet=CharSet.Unicode)] public static extern int GetWindowTextW(IntPtr h, System.Text.StringBuilder sb, int max);
}
'@

[GuestWindow]::SetProcessDPIAware() | Out-Null
Add-Type -AssemblyName System.Drawing

try {
    $p = Start-Process -FilePath (Join-Path $base 'SimpleFilesCompressorGUI.exe') -PassThru
    $hwnd = [IntPtr]::Zero
    for ($i = 0; $i -lt 80; $i++) {
        Start-Sleep -Milliseconds 150
        $p.Refresh()
        if ($p.HasExited) { break }
        $hwnd = $p.MainWindowHandle
        if ($hwnd -ne [IntPtr]::Zero) { break }
    }
    if ($hwnd -eq [IntPtr]::Zero) {
        Log ('FAIL NO_WINDOW exited=' + $p.HasExited)
        exit 1
    }
    [GuestWindow]::ShowWindow($hwnd, 9) | Out-Null
    [GuestWindow]::SetWindowPos($hwnd, [IntPtr](-1), 100, 50, 0, 0, 0x0003) | Out-Null
    [GuestWindow]::SetForegroundWindow($hwnd) | Out-Null
    Start-Sleep -Milliseconds 900
    $sb = New-Object System.Text.StringBuilder 256
    [GuestWindow]::GetWindowTextW($hwnd, $sb, 256) | Out-Null
    $r = New-Object GuestWindow+RECT
    [GuestWindow]::GetWindowRect($hwnd, [ref]$r) | Out-Null
    $c = New-Object GuestWindow+RECT
    [GuestWindow]::GetClientRect($hwnd, [ref]$c) | Out-Null
    $w = $r.Right - $r.Left
    $h = $r.Bottom - $r.Top
    $bmp = New-Object System.Drawing.Bitmap($w, $h)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size($w, $h)))
    $g.Dispose()
    $out = Join-Path $base 'screen.png'
    $bmp.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Log ('WINDOW title=' + $sb.ToString() + ' rect=' + $r.Left + ',' + $r.Top + ' ' + $w + 'x' + $h + ' client=' + ($c.Right - $c.Left) + 'x' + ($c.Bottom - $c.Top) + ' saved=' + $out)
    $p.CloseMainWindow() | Out-Null
    Start-Sleep -Milliseconds 500
    if (-not $p.HasExited) { $p.Kill() }
    Start-Sleep -Milliseconds 300
    Log 'SMOKE_PASS'
} catch {
    Log ('FAIL ' + $_.Exception.Message)
}

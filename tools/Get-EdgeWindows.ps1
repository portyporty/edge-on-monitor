# Dev helper: reports where every Edge browser frame currently sits.

Add-Type -AssemblyName System.Windows.Forms

Add-Type @'
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public static class Win {
    public delegate bool EnumProc(IntPtr hWnd, IntPtr lParam);

    [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc cb, IntPtr p);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr h, uint cmd);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetClassName(IntPtr h, StringBuilder s, int max);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern int GetWindowText(IntPtr h, StringBuilder s, int max);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);

    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int Left, Top, Right, Bottom; }

    public static List<IntPtr> TopLevel() {
        var list = new List<IntPtr>();
        EnumWindows((h, p) => { list.Add(h); return true; }, IntPtr.Zero);
        return list;
    }
}
'@

function Get-EdgeWindows {
    $result = @()
    foreach ($handle in [Win]::TopLevel()) {
        if (-not [Win]::IsWindowVisible($handle)) { continue }
        if ([Win]::GetWindow($handle, 4) -ne [IntPtr]::Zero) { continue }

        $class = New-Object System.Text.StringBuilder 64
        [void][Win]::GetClassName($handle, $class, 64)
        if ($class.ToString() -ne 'Chrome_WidgetWin_1') { continue }

        $processId = 0
        [void][Win]::GetWindowThreadProcessId($handle, [ref]$processId)
        $process = Get-Process -Id $processId -ErrorAction SilentlyContinue
        if (-not $process -or $process.ProcessName -ne 'msedge') { continue }

        $rect = New-Object Win+RECT
        [void][Win]::GetWindowRect($handle, [ref]$rect)
        $width = $rect.Right - $rect.Left
        $height = $rect.Bottom - $rect.Top
        if ($width -lt 200 -or $height -lt 200) { continue }

        $title = New-Object System.Text.StringBuilder 256
        [void][Win]::GetWindowText($handle, $title, 256)

        $screen = [System.Windows.Forms.Screen]::FromHandle($handle)

        $result += [PSCustomObject]@{
            Handle    = $handle
            Monitor   = $screen.DeviceName
            Primary   = $screen.Primary
            Maximized = [Win]::IsZoomed($handle)
            Rect      = "$($rect.Left),$($rect.Top) ${width}x${height}"
            Title     = $title.ToString()
        }
    }
    return $result
}

function Move-WindowToSecondary {
    param([Parameter(Mandatory)][IntPtr]$Handle)

    $secondary = [System.Windows.Forms.Screen]::AllScreens | Where-Object { -not $_.Primary } | Select-Object -First 1
    if (-not $secondary) { throw 'No secondary monitor found.' }

    $area = $secondary.WorkingArea
    [void][Win]::ShowWindow($Handle, 9)
    [void][Win]::SetWindowPos($Handle, [IntPtr]::Zero, $area.X, $area.Y, $area.Width, $area.Height, 0x0004)
    [void][Win]::ShowWindow($Handle, 3)
    [void][Win]::SetForegroundWindow($Handle)
}

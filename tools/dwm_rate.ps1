# The desktop compositor's refreshes and composed frames per second (DWM).
# ~1/s = the displays are off (power saving): presents are throttled and
# frame-rate tests measure nothing. Used by hifps_test.ps1.
Add-Type @"
using System; using System.Runtime.InteropServices;
[StructLayout(LayoutKind.Sequential)] public struct UNSIGNED_RATIO { public uint num, den; }
[StructLayout(LayoutKind.Sequential, Pack=1)] public struct TI {
  public uint cbSize; public UNSIGNED_RATIO rateRefresh; public ulong qpcRefreshPeriod; public UNSIGNED_RATIO rateCompose;
  public ulong qpcVBlank, cRefresh; public uint cDXRefresh; public ulong qpcCompose, cFrame; public uint cDXPresent;
  public ulong cRefreshFrame, cFrameSubmitted; public uint cDXPresentSubmitted; public ulong cFrameConfirmed; public uint cDXPresentConfirmed;
  public ulong cRefreshConfirmed; public uint cDXRefreshConfirmed; public ulong cFramesLate; public uint cFramesOutstanding;
  public ulong cFrameDisplayed, qpcFrameDisplayed, cRefreshFrameDisplayed, cFrameComplete, qpcFrameComplete, cFramePending, qpcFramePending,
    cFramesDisplayed, cFramesComplete, cFramesPending, cFramesAvailable, cFramesDropped, cFramesMissed, cRefreshNextDisplayed, cRefreshNextPresented,
    cRefreshesDisplayed, cRefreshesPresented, cRefreshStarted, cPixelsReceived, cPixelsDrawn, cBuffersEmpty; }
public class G { [DllImport("dwmapi.dll")] public static extern int DwmGetCompositionTimingInfo(IntPtr h, ref TI t); }
"@
function Get-TI { $t = New-Object TI; $t.cbSize = [Runtime.InteropServices.Marshal]::SizeOf($t); [void][G]::DwmGetCompositionTimingInfo([IntPtr]::Zero, [ref]$t); $t }
$a = Get-TI; Start-Sleep -Milliseconds 1000; $b = Get-TI
"DWM: refreshes/s $($b.cRefresh - $a.cRefresh), composed frames/s $($b.cFrame - $a.cFrame), refresh $($b.rateRefresh.num)/$($b.rateRefresh.den)"

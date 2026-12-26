param([int]$ProcId, [string]$Out)
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System; using System.Runtime.InteropServices;
public class W { public delegate bool P(IntPtr h, IntPtr l); [DllImport("user32.dll")] public static extern bool EnumWindows(P p, IntPtr l); [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint p); [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f); [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out R r); [DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); public struct R { public int L, T, Ri, B; }
public static IntPtr Find(uint pid) { IntPtr best = IntPtr.Zero; int area = 0; EnumWindows((h, l) => { uint p; GetWindowThreadProcessId(h, out p); R r; if (p == pid && IsWindowVisible(h) && GetClientRect(h, out r) && r.Ri * r.B > area) { area = r.Ri * r.B; best = h; } return true; }, IntPtr.Zero); return best; } }
'@
[W]::SetProcessDPIAware() | Out-Null
$h = [W]::Find($ProcId); if ($h -eq [IntPtr]::Zero) { "no window for process $ProcId"; exit 1 }
$r = New-Object W+R; [W]::GetClientRect($h, [ref]$r) | Out-Null
$b = New-Object Drawing.Bitmap $r.Ri, $r.B; $g = [Drawing.Graphics]::FromImage($b); $dc = $g.GetHdc(); [W]::PrintWindow($h, $dc, 3) | Out-Null; $g.ReleaseHdc($dc); $b.Save($Out); "$($r.Ri)x$($r.B) saved"

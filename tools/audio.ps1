# audio.ps1 -ProcId n -Seconds s : peak output level of one process's audio session, sampled over time
param([int]$ProcId, [int]$Seconds = 6)
Add-Type @'
using System; using System.Runtime.InteropServices; using System.Collections.Generic;
[ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")] class MMDE {}
[Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)] interface IEnum { int a(); int GetDefaultAudioEndpoint(int f, int r, out IDev d); }
[Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)] interface IDev { int Activate(ref Guid id, int c, IntPtr p, [MarshalAs(UnmanagedType.IUnknown)] out object o); }
[Guid("77AA99A0-1BD6-484F-8BC7-2C654C9A9B6F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)] interface IMgr { int a(); int b(); int GetSessionEnumerator(out ISE e); }
[Guid("E2F5BB11-0570-40CA-ACDD-3AA01277DEE8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)] interface ISE { int GetCount(out int n); int GetSession(int i, [MarshalAs(UnmanagedType.IUnknown)] out object s); }
[Guid("bfb7ff88-7239-4fc9-8fa2-07c950be9c6d"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)] interface ISC2 { int a(); int b(); int c(); int d(); int e(); int f(); int g(); int h(); int i(); int j(); int k(); int GetProcessId(out uint p); }
[Guid("C02216F6-8C67-4B5B-9D00-D008E73E0064"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)] interface IMeter { int GetPeakValue(out float p); }
public class A { public static float Peak(uint pid, out int sessions) { sessions = 0; float best = 0; IDev d; ((IEnum)new MMDE()).GetDefaultAudioEndpoint(0, 1, out d); Guid g = typeof(IMgr).GUID; object o; d.Activate(ref g, 23, IntPtr.Zero, out o); ISE e; ((IMgr)o).GetSessionEnumerator(out e); int n; e.GetCount(out n);
 for (int i = 0; i < n; i++) { object s; e.GetSession(i, out s); uint p; ((ISC2)s).GetProcessId(out p); if (p == pid) { sessions++; float v; ((IMeter)s).GetPeakValue(out v); best = Math.Max(best, v); } } return best; } }
'@
$m = 0.0; $on = 0; $n = 0; $s = 0; $t = Get-Date
while (((Get-Date) - $t).TotalSeconds -lt $Seconds) { $p = [A]::Peak($ProcId, [ref]$s); if ($p -gt 0.001) { $on++ }; if ($p -gt $m) { $m = $p }; $n++; Start-Sleep -Milliseconds 100 }
"audio sessions $s, peak {0:N3}, sound in $on of $n samples" -f $m

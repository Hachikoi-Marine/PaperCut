# Installs, updates and removes the app for real, but with its folders pointed inside -Out, under
# names of its own, so an installed copy is left alone.
# Only its own startup and uninstall registry entries are touched, and removed again.
param([Parameter(Mandatory)][string]$Exe, [Parameter(Mandatory)][string]$Out)
$ErrorActionPreference='Stop'
$about=Get-Content "$PSScriptRoot\..\app\about.blood" -Raw
function About($key){ [regex]::Match($about,"const ${key}: str = `"(.*)`"").Groups[1].Value }
$name=About NAME; $file=About FILE; $tray=$about -match 'BACKGROUND: bool = true'; $copies=if($tray){2}else{1}
$cv='HKCU:\Software\Microsoft\Windows\CurrentVersion'
if ((Test-Path "$cv\Uninstall\$file Test") -or (Get-ItemProperty "$cv\Run")."$name Test") { throw 'left over from an earlier test; remove it first.' }
if (Test-Path $Out) { throw "$Out already exists" }
$Out=(New-Item -ItemType Directory $Out).FullName
New-Item -ItemType Directory "$Out\setup","$Out\local","$Out\temp","$Out\roaming\Microsoft\Windows\Start Menu\Programs" | Out-Null
Copy-Item $Exe "$Out\setup\$file-Setup.exe"
$feed="$Out\feed"; New-Item -ItemType Directory $feed | Out-Null; Copy-Item $Exe "$feed\$file-Setup.exe"
$hash=(Get-FileHash $Exe).Hash.ToLower()
function Release($version,$digest){ @{tag_name="v$version";assets=@(@{name="$file-Setup.exe";digest="sha256:$digest"})} | ConvertTo-Json -Depth 5 | Set-Content "$feed\latest.json" }
Release '0.0.1' $hash
Add-Type @'
using System; using System.Runtime.InteropServices; using System.Threading;
public static class T {
  [DllImport("user32", CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string c, string t);
  [DllImport("user32")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32")] public static extern uint GetDpiForWindow(IntPtr h);
  [DllImport("user32")] public static extern IntPtr GetClassLongPtr(IntPtr h, int i);
  [DllImport("user32")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
  public struct P { public int X, Y; }
  [DllImport("user32")] public static extern bool ClientToScreen(IntPtr h, ref P p);
  public static IntPtr Wait(string c, string t){ for(int i=0;i<100;i++){ var h=FindWindow(c,t); if(h!=IntPtr.Zero) return h; Thread.Sleep(100);} throw new Exception("no window: "+t); }
  public static void Click(IntPtr h,double x,double y){ double s=GetDpiForWindow(h)/96.0; var p=(IntPtr)(((int)(y*s)<<16)|((int)(x*s)&0xFFFF)); PostMessage(h,0x200,IntPtr.Zero,p); Thread.Sleep(60); PostMessage(h,0x201,(IntPtr)1,p); Thread.Sleep(60); PostMessage(h,0x202,IntPtr.Zero,p); Thread.Sleep(350); }
}
'@
[void][T]::SetProcessDpiAwarenessContext([IntPtr](-4))
$old=@{}; foreach($n in 'LOCALAPPDATA','APPDATA','TEMP','TMP','PAPERCUT_TEST','PAPERCUT_TEST_FEED','PAPERCUT_TEST_GUARDED'){ $old[$n]=[Environment]::GetEnvironmentVariable($n) }
function Sandbox { $env:LOCALAPPDATA="$Out\local"; $env:APPDATA="$Out\roaming"; $env:TEMP=$env:TMP="$Out\temp"; $env:PAPERCUT_TEST='1'; $env:PAPERCUT_TEST_FEED='file:///'+$feed.Replace('\','/')+'/' }
function Restore { foreach($n in $old.Keys){ [Environment]::SetEnvironmentVariable($n,$old[$n]) } }
function Launch($file,$a){ Sandbox; try { if($a){ Start-Process $file $a -PassThru }else{ Start-Process $file -PassThru } } finally { Restore } }
$fail=0
function Ours { @(Get-Process "$file*" -ErrorAction SilentlyContinue | Where-Object Path -like "$Out\*") }
function Check($what,$ok){ if($ok){"ok    $what"}else{"FAIL  $what"; $script:fail++} }
function Until($f){ for($i=0;$i -lt 120;$i++){ if(& $f){return $true}; Start-Sleep -Milliseconds 100 }; $false }
$app="$Out\local\Programs\$file\$file.exe"; $lnk="$Out\roaming\Microsoft\Windows\Start Menu\Programs\$name.lnk"
function Startup { (Get-ItemProperty "$cv\Run")."$name Test" }
try {
  # As on a computer with ransomware protection: the first install asks, and Not now goes on without it.
  $env:PAPERCUT_TEST_GUARDED='1'; $p=Launch "$Out\setup\$file-Setup.exe"; $env:PAPERCUT_TEST_GUARDED=$old['PAPERCUT_TEST_GUARDED']; $h=[T]::Wait('BloodUiWindowClass',"Install $name Test"); Start-Sleep -Milliseconds 900
  & "$PSScriptRoot\shot.ps1" -ProcId $p.Id -Out "$Out\install"
  Check 'the window has an icon' ([T]::GetClassLongPtr($h,-14) -ne [IntPtr]::Zero)
  [T]::Click($h,210,316); Start-Sleep -Milliseconds 1200
  & "$PSScriptRoot\shot.ps1" -ProcId $p.Id -Out "$Out\ask"
  Check 'asks to be let through the ransomware protection' (-not $p.HasExited)
  [T]::Click($h,165,340)
  $w=[T]::Wait('BloodUiWindowClass',"$name Test"); Start-Sleep -Milliseconds 900
  $q=Ours | Where-Object MainWindowHandle -eq $w; & "$PSScriptRoot\shot.ps1" -ProcId $q.Id -Out "$Out\app"
  Check 'installs, then opens the settings' ($p.HasExited -and $q.Path -eq $app)
  Check 'never starts with Windows' (-not (Startup))
  Check 'Start menu entry points to it' ((New-Object -ComObject WScript.Shell).CreateShortcut($lnk).TargetPath -eq $app)
  Check 'listed under installed apps' ((Get-ItemProperty "$cv\Uninstall\$file Test").UninstallString -eq "`"$app`" --uninstall")
  Check 'the publisher is shown' ((Get-ItemProperty "$cv\Uninstall\$file Test").Publisher -eq (About PUBLISHER) -and (Get-Item $app).VersionInfo.CompanyName -eq (About PUBLISHER))
  $set="$Out\local\Programs\$file\settings.json"; Set-Content $set '{"note":"mine","tips":false}'
  Check 'the right number of copies running' (Until { @(Ours).Count -eq $copies })

  # Update while it is running.
    $p=Launch "$Out\setup\$file-Setup.exe"; $h=[T]::Wait('BloodUiWindowClass',"Install $name Test"); Start-Sleep -Milliseconds 900
  & "$PSScriptRoot\shot.ps1" -ProcId $p.Id -Out "$Out\update"
  $before=@(Ours).Id; [T]::Click($h,210,316)
  Check 'updating replaces the running copy' (Until { $p.HasExited -and @(Ours | Where-Object Id -notin $before).Count -eq $copies })
  Check 'updating keeps your settings' ((Get-Content $set -Raw | ConvertFrom-Json).note -eq 'mine')

  # A newer release appears.
  Add-Type -AssemblyName UIAutomationClient,UIAutomationTypes
  # The update button, by what it says right now.
  function Button($like){
    $w=[T]::FindWindow('BloodUiWindowClass',"$name Test"); if($w -eq [IntPtr]::Zero){ return }
    try { [Windows.Automation.AutomationElement]::FromHandle($w).FindAll('Descendants',[Windows.Automation.Condition]::TrueCondition) | Where-Object { $_.Current.Name -like $like -and $_.Current.ControlType.ProgrammaticName -eq 'ControlType.Button' } | Select-Object -First 1 } catch {}
  }
  function Press($like){ $b=Button $like; $r=$b.Current.BoundingRectangle; $w=[T]::FindWindow('BloodUiWindowClass',"$name Test"); $p=New-Object T+P; [void][T]::ClientToScreen($w,[ref]$p); $k=[T]::GetDpiForWindow($w)/96.0; [T]::Click($w,($r.X+$r.Width/2-$p.X)/$k,($r.Y+$r.Height/2-$p.Y)/$k) }
  function AppShot($n){ $q=Ours | Where-Object MainWindowTitle -eq "$name Test" | Select-Object -First 1; & "$PSScriptRoot\shot.ps1" -ProcId $q.Id -Out "$Out\$n" }
  Check 'an older release is not offered' (Until { Button 'Check for updates' })
  Press 'Check for updates'; Check 'it says when there is nothing newer' (Until { Button 'Up to date' }); AppShot 'newest'
  Release '99.1.2' ('0'*64); Press 'Up to date'
  Check 'the button turns into the update' (Until { Button 'Update to 99.1.2' }); AppShot 'offer'
  $before=@(Ours).Id; Press 'Update to 99.1.2'; Start-Sleep -Milliseconds 1500; AppShot 'damaged'
  Check 'a download that does not match is refused and deleted' ((Until { Button 'Update to 99.1.2' }) -and -not (Test-Path "$Out\temp\$file-Update.exe") -and @($before | Where-Object { $_ -notin @(Ours).Id }).Count -eq 0)
  # An even newer one came out in the meantime: that is the one to install.
  Release '99.1.3' $hash; Press 'Update to 99.1.2'
  Check 'one press installs the newest one and reopens it' (Until { $now=@(Ours).Id; @($now | Where-Object { $_ -in $before }).Count -eq 0 -and $now.Count -eq $copies -and [T]::FindWindow('BloodUiWindowClass',"$name Test") -ne [IntPtr]::Zero })
  Check 'and offers the next one by itself' (Until { Button 'Update to 99.1.3' })
  Check 'your settings are kept' ((Get-Content $set -Raw | ConvertFrom-Json).note -eq 'mine' -and -not (Startup))

  $m="$Out\local\Programs\$file\media\0123456789abcdef"; New-Item -ItemType Directory $m,"$m\..\export" -Force | Out-Null; foreach($f in "$m\edit.mkv","$m\ok","$m\..\export\part0.mp4"){ Set-Content $f 'x' }
  $p=Launch $app '--uninstall'; $d=[T]::Wait('#32770',"$name Test"); [void][T]::PostMessage($d,0x111,[IntPtr]6,[IntPtr]::Zero); Start-Sleep -Milliseconds 700
  $d=[T]::Wait('#32770',"$name Test"); [void][T]::PostMessage($d,0x111,[IntPtr]2,[IntPtr]::Zero); [void](Until { $p.HasExited })
  Check 'uninstall stops it' (@(Ours).Count -eq 0)
  Check 'uninstall removes files, shortcut and entries' (-not (Test-Path "$Out\local\Programs\$file") -and -not (Test-Path $lnk) -and -not (Test-Path "$cv\Uninstall\$file Test") -and -not (Startup))
} finally {
  Ours | Stop-Process
  if((Startup) -like "*$Out*"){ Remove-ItemProperty "$cv\Run" "$name Test" }
  if((Get-ItemProperty "$cv\Uninstall\$file Test" -ErrorAction SilentlyContinue).InstallLocation -like "$Out*"){ Remove-Item "$cv\Uninstall\$file Test" }
  if($fail){"$fail FAILED"}else{'done'}
}

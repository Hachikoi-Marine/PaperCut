# Fetches the ffmpeg that the setup file carries, checks it, and packs it with Windows' own LZMS.
# The packed file starts with the real size in 8 bytes. host_win.c unpacks it.
param([string]$Zip)
$ErrorActionPreference = 'Stop'
$url = 'https://github.com/GyanD/codexffmpeg/releases/download/9.1/ffmpeg-9.1-essentials_build.zip'
$sha = 'b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd'
$root = Split-Path $PSScriptRoot; $dir = Join-Path $root 'build'; New-Item -ItemType Directory -Force $dir | Out-Null
if (-not $Zip) { $Zip = Join-Path $dir 'ffmpeg.zip'; if (-not (Test-Path $Zip)) { Invoke-WebRequest $url -OutFile $Zip } }
if ((Get-FileHash $Zip -Algorithm SHA256).Hash -ne $sha) { throw "$Zip isn't the ffmpeg this was made for" }
Add-Type -AssemblyName System.IO.Compression.FileSystem
$z = [IO.Compression.ZipFile]::OpenRead($Zip)
try {
    $e = $z.Entries | Where-Object FullName -like '*/bin/ffmpeg.exe'
    $m = [IO.MemoryStream]::new(); $s = $e.Open(); $s.CopyTo($m); $s.Dispose(); $raw = $m.ToArray()
} finally { $z.Dispose() }
Add-Type -Namespace Win -Name Pack -MemberDefinition @'
[DllImport("cabinet.dll", SetLastError = true)] public static extern bool CreateCompressor(uint algorithm, IntPtr alloc, out IntPtr h);
[DllImport("cabinet.dll", SetLastError = true)] public static extern bool Compress(IntPtr h, byte[] src, UIntPtr n, byte[] dst, UIntPtr cap, out UIntPtr got);
[DllImport("cabinet.dll")] public static extern bool CloseCompressor(IntPtr h);
'@
$h = [IntPtr]::Zero; if (-not [Win.Pack]::CreateCompressor(5, [IntPtr]::Zero, [ref]$h)) { throw 'no compressor' }
$buf = [byte[]]::new($raw.Length + 1MB); $got = [UIntPtr]::Zero
if (-not [Win.Pack]::Compress($h, $raw, [UIntPtr][uint64]$raw.Length, $buf, [UIntPtr][uint64]$buf.Length, [ref]$got)) { throw 'packing failed' }
[void][Win.Pack]::CloseCompressor($h)
$f = [IO.File]::Create((Join-Path $dir 'ffmpeg.packed'))
$f.Write([BitConverter]::GetBytes([uint64]$raw.Length), 0, 8); $f.Write($buf, 0, [int][uint64]$got); $f.Dispose()
"packed ffmpeg: $([math]::Round($raw.Length / 1MB)) MB into $([math]::Round([uint64]$got / 1MB)) MB"

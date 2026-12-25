# Used by UmberfieldUninstaller.iss for the user's own files. Reads the paths from list.txt in the work folder, writes answer.txt there.
#   size      how many files and how big        zip      saves them in -Target and checks the result
#   recycle   moves them to the Recycle Bin     power    puts back the Windows settings noted in -Target (Modular DAW's System Check)
# Exit code 0 only if everything worked. Works with the Windows PowerShell 5.1 that every Windows 10 and 11 has.
param([string]$Mode, [string]$Work, [string]$Docs, [string]$AppData, [string]$Target)
$ErrorActionPreference = 'Stop'

function Say([string]$text) { [IO.File]::WriteAllText("$Work\answer.txt", $text, (New-Object Text.UTF8Encoding $true)) }
function Is-Link($item) { [bool]$item.LinkType }      # a junction or symbolic link, not a OneDrive file
function Files([string]$path) {                       # every file under a path, not following links
    $item = Get-Item -LiteralPath $path -Force
    if (-not $item.PSIsContainer) { return $item }
    $todo = New-Object Collections.Stack; $todo.Push($item)
    while ($todo.Count) {
        foreach ($child in Get-ChildItem -LiteralPath $todo.Pop().FullName -Force) {
            if (-not $child.PSIsContainer) { $child } elseif (-not (Is-Link $child)) { $todo.Push($child) }
        }
    }
}
function Entry-Name([string]$file) {
    foreach ($base in @(@($AppData, 'App data'), @($Docs, 'Documents'))) {
        $top = $base[0].TrimEnd('\') + '\'
        if ($file.StartsWith($top, [StringComparison]::OrdinalIgnoreCase)) { return $base[1] + '/' + $file.Substring($top.Length).Replace('\', '/') }
    }
    throw "$file is outside Documents and AppData"
}

try {
    $paths = @([IO.File]::ReadAllLines("$Work\list.txt") | Where-Object { $_ })
    if ($Mode -eq 'size') {
        $files = @($paths | ForEach-Object { Files $_ })
        $bytes = [double]($files | Measure-Object Length -Sum).Sum
        $size = if ($bytes -ge 1GB) { '{0:0.0} GB' -f ($bytes / 1GB) } elseif ($bytes -ge 1MB) { '{0:0} MB' -f ($bytes / 1MB) } else { '{0:0} KB' -f [Math]::Ceiling($bytes / 1KB) }
        $count = if ($files.Count -eq 1) { '1 file' } else { "$($files.Count) files" }
        Say "$count, $size"
    }
    elseif ($Mode -eq 'zip') {
        Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
        $files = @($paths | ForEach-Object { Files $_ } | Sort-Object FullName -Unique)
        $bytes = [double]($files | Measure-Object Length -Sum).Sum
        $root = [IO.Path]::GetPathRoot($Target)
        if ($root -match '^[A-Za-z]:' -and (New-Object IO.DriveInfo $root).AvailableFreeSpace -lt $bytes + 50MB) { throw "There is not enough room on $root for the zip." }
        $made = $false
        try {
            $zip = [IO.Compression.ZipFile]::Open($Target, 'Create'); $made = $true
            try {
                foreach ($f in $files) { [void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $f.FullName, (Entry-Name $f.FullName), 'Fastest') }
                $w = New-Object IO.StreamWriter ($zip.CreateEntry('HOW TO RESTORE.txt').Open()), (New-Object Text.UTF8Encoding $true)
                $w.Write((@("Your Umberfield Audio files, saved by the Umberfield Uninstaller on $(Get-Date -Format yyyy-MM-dd).", '',
                    'To put them back, copy what is inside each folder of this zip to:', "  Documents   $Docs", "  App data    $AppData", '',
                    'Presets are in "Documents/Umberfield Presets" (older ones in "Documents/uFx Presets"), The Workshop''s rigs in "Documents/The Workshop" and its NAMs, IRs and',
                    'patches in "App data/The Workshop". Modular DAW sessions, with their recordings, are in "Documents/Modular DAW".') -join "`r`n"))
                $w.Dispose()
            } finally { $zip.Dispose() }
            # read all of it back, and compare the count and the sizes with the files on the disk
            $zip = [IO.Compression.ZipFile]::OpenRead($Target)
            try {
                $sizes = @{}; $buffer = New-Object byte[] 1048576
                foreach ($e in $zip.Entries) { $s = $e.Open(); $n = [long]0; while (($k = $s.Read($buffer, 0, $buffer.Length)) -gt 0) { $n += $k }; $s.Dispose(); $sizes[$e.FullName] = $n }
            } finally { $zip.Dispose() }
            if ($sizes.Count -ne $files.Count + 1) { throw 'The zip is not complete.' }
            foreach ($f in $files) { if ($sizes[(Entry-Name $f.FullName)] -ne (Get-Item -LiteralPath $f.FullName -Force).Length) { throw "$($f.FullName) changed while it was being saved." } }
        } catch { if ($made) { Remove-Item -LiteralPath $Target -Force -ErrorAction SilentlyContinue }; throw }
        Say "Saved $($files.Count) files in $Target"
    }
    elseif ($Mode -eq 'recycle') {
        Add-Type -AssemblyName Microsoft.VisualBasic
        $bad = @()
        foreach ($p in $paths) {
            try {
                $item = Get-Item -LiteralPath $p -Force
                if (Is-Link $item) { if ($item.PSIsContainer) { [IO.Directory]::Delete($p) } else { [IO.File]::Delete($p) } }      # the link, never what it leads to
                elseif ($item.PSIsContainer) { [Microsoft.VisualBasic.FileIO.FileSystem]::DeleteDirectory($p, 'OnlyErrorDialogs', 'SendToRecycleBin') }
                else { [Microsoft.VisualBasic.FileIO.FileSystem]::DeleteFile($p, 'OnlyErrorDialogs', 'SendToRecycleBin') }
            } catch { }
            if (Test-Path -LiteralPath $p) { $bad += $p }
        }
        if ($bad) { throw ($bad -join "`r`n") }
        Say 'Moved to the Recycle Bin'
    }
    elseif ($Mode -eq 'power') {
        $guid = '^[0-9a-fA-F]{8}(-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}$'
        $undo = ([xml][IO.File]::ReadAllText($Target)).DocumentElement
        $bad = @()
        function Cfg { & "$env:SystemRoot\System32\powercfg.exe" @args | Out-Null; if ($LASTEXITCODE) { $script:bad += "powercfg $args" } }
        foreach ($e in @($undo.ChildNodes | Where-Object { $_.LocalName -in 'usb', 'cpumin' })) {
            if ($e.GetAttribute('plan') -notmatch $guid) { continue }
            $setting = if ($e.LocalName -eq 'usb') { '2a737441-1930-4402-8d77-b2bebba308a3', '48e6b7a6-50f5-4782-a5d4-53bb8f07e226' } else { '54533251-82be-4824-96c1-47b60b740d00', '893dee8e-2bef-41e0-89c6-b55d0929964c' }
            if ($e.GetAttribute('ac') -match '^\d{1,3}$') { Cfg /setacvalueindex ($e.GetAttribute('plan')) $setting[0] $setting[1] ($e.GetAttribute('ac')) }
            if ($e.LocalName -eq 'usb' -and $e.GetAttribute('dc') -match '^\d{1,3}$') { Cfg /setdcvalueindex ($e.GetAttribute('plan')) $setting[0] $setting[1] ($e.GetAttribute('dc')) }
        }
        $plan = $undo.SelectSingleNode('powerplan')
        if ($plan -and $plan.GetAttribute('plan') -match $guid) { Cfg /setactive ($plan.GetAttribute('plan')) } elseif ($undo.SelectSingleNode('usb|cpumin')) { Cfg /setactive SCHEME_CURRENT }
        $prio = $undo.SelectSingleNode('priority')
        if ($prio -and $prio.GetAttribute('value') -match '^\d{1,3}$') {
            $key = 'HKLM:\SYSTEM\CurrentControlSet\Control\PriorityControl'
            if ((Get-ItemProperty $key).Win32PrioritySeparation -eq 24) { Set-ItemProperty $key Win32PrioritySeparation ([int]$prio.GetAttribute('value')) }      # 24 is what the System Check set
        }
        if ($bad) { throw ('Windows refused: ' + ($bad -join ', ')) }
        Say 'The Windows settings are back as they were'
    }
    else { throw "Unknown mode $Mode" }
    exit 0
} catch { Say $_.Exception.Message; exit 1 }

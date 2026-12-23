<#
.SYNOPSIS
    Pick a mod from the repo with the arrow keys, then compile and deploy it
    with build.ps1. build.bat runs this when started without arguments.

.DESCRIPTION
    Up/Down (or k/j), Home/End, a number to jump (two digits typed
    quickly for 10 and up), Enter to build, Esc/q to quit.
    Arguments are passed through to build.ps1 (e.g. -CompileOnly, -Release).
#>
$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path $PSScriptRoot -Parent
$BuildScript = Join-Path $PSScriptRoot 'build.ps1'

# One entry per repo folder that has a *.wh.cpp, with @name/@version from its
# ==WindhawkMod== block.
function Get-Mods {
    foreach ($dir in Get-ChildItem $RepoRoot -Directory | Sort-Object Name) {
        $src = Join-Path $dir.FullName "$($dir.Name).wh.cpp"
        if (-not (Test-Path $src)) {
            $src = Get-ChildItem $dir.FullName -Filter '*.wh.cpp' -File |
                Select-Object -First 1 -ExpandProperty FullName
        }
        if (-not $src) { continue }
        $name = ''; $version = ''
        foreach ($line in Get-Content $src -TotalCount 40 -Encoding UTF8) {
            if ($line -match '^\s*//\s*@name\s+(.*?)\s*$') { $name = $Matches[1] }
            elseif ($line -match '^\s*//\s*@version\s+(.*?)\s*$') { $version = $Matches[1] }
            elseif ($line -match '==/WindhawkMod==') { break }
        }
        [pscustomobject]@{ Folder = $dir.Name; Name = $name; Version = $version }
    }
}

function Show-Menu($mods) {
    $width = ($mods | ForEach-Object { $_.Folder.Length } | Measure-Object -Maximum).Maximum
    $verWidth = ($mods | ForEach-Object { $_.Version.Length } | Measure-Object -Maximum).Maximum

    Write-Host ''
    Write-Host "  DanRotaru's Windhawk mod build" -ForegroundColor Cyan
    Write-Host '  Up/Down select   Enter build   Esc quit' -ForegroundColor DarkGray
    Write-Host ''
    # Reserve the lines first so the console has scrolled before the cursor
    # position is taken. In a short window only some of the mods fit (4 header
    # lines above, the cursor line below); the list scrolls with the selection.
    $rows = [Math]::Max(1, [Math]::Min($mods.Count, [Console]::WindowHeight - 5))
    for ($i = 0; $i -lt $rows; $i++) { Write-Host '' }
    $top = [Console]::CursorTop - $rows

    $numWidth = "$($mods.Count)".Length
    $typed = 0  # number typed so far, and when its last digit came
    $typedAt = [DateTime]::MinValue
    $sel = 0
    $first = 0  # index of the mod on the first visible row
    $cursorWas = [Console]::CursorVisible
    [Console]::CursorVisible = $false
    try {
        while ($true) {
            $lineWidth = [Math]::Max(1, [Console]::WindowWidth - 1)
            if ($sel -lt $first) { $first = $sel }
            elseif ($sel -ge $first + $rows) { $first = $sel - $rows + 1 }
            $last = $first + $rows - 1
            for ($i = $first; $i -le $last; $i++) {
                [Console]::SetCursorPosition(0, $top + $i - $first)
                $m = $mods[$i]
                $key = "$($i + 1)".PadLeft($numWidth)
                # ^ / v in the first column: more mods above / below.
                $more = if ($i -eq $first -and $first -gt 0) { '^' }
                        elseif ($i -eq $last -and $last -lt $mods.Count - 1) { 'v' }
                        else { ' ' }
                $text = ('{0} {1} {2} {3}  {4}  {5}' -f $more,
                    $(if ($i -eq $sel) { '>' } else { ' ' }), $key,
                    $m.Folder.PadRight($width), $m.Version.PadRight($verWidth), $m.Name)
                if ($text.Length -gt $lineWidth) { $text = $text.Substring(0, $lineWidth) }
                $text = $text.PadRight($lineWidth)
                if ($i -eq $sel) {
                    Write-Host $text -ForegroundColor Black -BackgroundColor Cyan -NoNewline
                } else {
                    Write-Host $text -NoNewline
                }
            }
            [Console]::SetCursorPosition(0, $top + $rows)

            $k = [Console]::ReadKey($true)
            switch ($k.Key) {
                'UpArrow'   { $sel = ($sel - 1 + $mods.Count) % $mods.Count }
                'DownArrow' { $sel = ($sel + 1) % $mods.Count }
                'K'         { $sel = ($sel - 1 + $mods.Count) % $mods.Count }
                'J'         { $sel = ($sel + 1) % $mods.Count }
                'Home'      { $sel = 0 }
                'End'       { $sel = $mods.Count - 1 }
                'Enter'     { return $mods[$sel] }
                'Escape'    { return $null }
                'Q'         { return $null }
            }
            if ($k.KeyChar -ge '0' -and $k.KeyChar -le '9') {
                # A digit soon after another one extends it (1, 2 -> 12) if
                # there is such a mod; otherwise it starts a new number.
                $digit = [int][string]$k.KeyChar
                $now = Get-Date
                $n = $typed * 10 + $digit
                if (($now - $typedAt).TotalSeconds -gt 1 -or $n -gt $mods.Count) { $n = $digit }
                $typed = $n
                $typedAt = $now
                if ($n -ge 1 -and $n -le $mods.Count) { $sel = $n - 1 }
            } else {
                $typed = 0
            }
        }
    } finally {
        [Console]::CursorVisible = $cursorWas
    }
}

$mods = @(Get-Mods)
if ($mods.Count -eq 0) {
    Write-Host "No mods (folders with a *.wh.cpp) found in $RepoRoot." -ForegroundColor Red
    exit 1
}

$choice = Show-Menu $mods
if (-not $choice) {
    Write-Host 'Cancelled.' -ForegroundColor DarkGray
    exit 0
}

Write-Host ''
Write-Host "Building $($choice.Folder)..." -ForegroundColor Cyan
Write-Host ''
try {
    & $BuildScript $choice.Folder @args
    exit $LASTEXITCODE
} catch {
    Write-Host "Build failed: $_" -ForegroundColor Red
    exit 1
}

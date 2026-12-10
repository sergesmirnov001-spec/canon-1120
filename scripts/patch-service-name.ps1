# Patches the hard-coded queue name in TheLane capt_queue_service.exe 0.0.59.
# The stock name is "Canon LBP-810" (13 chars). A replacement must fit in the
# original string's padding, so it must be <= 13 chars. "LBP-810-1120" is 13.
#
# This is version-specific. Keep a backup; verify the service starts afterwards.
# Requires elevated PowerShell if writing directly into Program Files.
param(
    [string]$InputPath = 'C:\Program Files\CanonCAPTDriver\bin\capt_queue_service.exe',
    [string]$OutputPath,
    [string]$NewName = 'LBP-810-1120'
)

$ErrorActionPreference = 'Stop'
if ($NewName.Length -gt 13) { throw 'NewName must be <= 13 characters to fit the stock string padding.' }

$bytes = [System.IO.File]::ReadAllBytes($InputPath)
$oldAscii = [System.Text.Encoding]::ASCII.GetBytes('Canon LBP-810')
$oldUni = [System.Text.Encoding]::Unicode.GetBytes('Canon LBP-810')
$newAscii = [System.Text.Encoding]::ASCII.GetBytes($NewName + "`0")
$newUni = [System.Text.Encoding]::Unicode.GetBytes($NewName + "`0")

function Find-All([byte[]]$haystack, [byte[]]$needle) {
    $hits = New-Object System.Collections.Generic.List[int]
    for ($i = 0; $i -le $haystack.Length - $needle.Length; $i++) {
        $ok = $true
        for ($j = 0; $j -lt $needle.Length; $j++) {
            if ($haystack[$i + $j] -ne $needle[$j]) { $ok = $false; break }
        }
        if ($ok) { $hits.Add($i) }
    }
    return $hits
}

$asciiHits = Find-All $bytes $oldAscii
$uniHits = Find-All $bytes $oldUni
if ($asciiHits.Count -eq 0 -and $uniHits.Count -eq 0) { throw 'Stock queue-name string not found; unsupported build.' }

foreach ($hit in $asciiHits) {
    for ($i = 0; $i -lt $newAscii.Length; $i++) { $bytes[$hit + $i] = $newAscii[$i] }
}
foreach ($hit in $uniHits) {
    for ($i = 0; $i -lt $newUni.Length; $i++) { $bytes[$hit + $i] = $newUni[$i] }
}

if (-not $OutputPath) { $OutputPath = $InputPath }
if ($OutputPath -ne $InputPath) {
    Copy-Item $InputPath $OutputPath -Force
}
[System.IO.File]::WriteAllBytes($OutputPath, $bytes)
"Patched $($asciiHits.Count) ASCII and $($uniHits.Count) UTF-16 occurrence(s) to '$NewName' in $OutputPath"

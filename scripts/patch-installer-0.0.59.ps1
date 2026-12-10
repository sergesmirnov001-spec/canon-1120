# Patches the official TheLane 0.0.59 installer to skip the buggy
# AssertNoLegacyTask() preflight call.
#
# Stock installer SHA-256:
#   0555D48F9BF4D94DF575E50EE7D8B4DE0D9AA36EB2F76681F982E68D57CEA51D
#
# The call is IL `call 0x06000059` at file offset 0xBD4:
#   original bytes: 28 59 00 00 06
#   patched bytes : 00 00 00 00 00  (five nops)
#
# The installer still fails later at CreateQueue with "Missing provider return
# code" on Windows 11; that is expected. finish-clean-install.ps1 handles the
# remaining queue/service setup.
param(
    [Parameter(Mandatory = $true)][string]$InputPath,
    [string]$OutputPath
)

$ErrorActionPreference = 'Stop'
$expectedHash = '0555D48F9BF4D94DF575E50EE7D8B4DE0D9AA36EB2F76681F982E68D57CEA51D'
$hash = (Get-FileHash $InputPath -Algorithm SHA256).Hash
if ($hash -ne $expectedHash) {
    throw "Unexpected installer hash: $hash. Expected $expectedHash (version 0.0.59-r4)."
}

$bytes = [System.IO.File]::ReadAllBytes($InputPath)
$offset = 0xBD4
$old = $bytes[$offset..($offset + 4)]
$expectedOld = [byte[]](0x28, 0x59, 0x00, 0x00, 0x06)
for ($i = 0; $i -lt 5; $i++) {
    if ($old[$i] -ne $expectedOld[$i]) {
        throw ("Unexpected bytes at 0x{0:X}: {1}" -f $offset, (($old | ForEach-Object { $_.ToString('X2') }) -join ' '))
    }
}
for ($i = 0; $i -lt 5; $i++) { $bytes[$offset + $i] = 0x00 }

if (-not $OutputPath) { $OutputPath = [System.IO.Path]::ChangeExtension($InputPath, '.patched.exe') }
[System.IO.File]::WriteAllBytes($OutputPath, $bytes)
"Patched installer written to: $OutputPath"
"Run it elevated, then run scripts\finish-clean-install.ps1 elevated."

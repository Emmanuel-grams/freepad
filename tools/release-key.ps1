# Freepad's release key: what makes an update believable. Freepad installs an update only when this key signed it,
# so whoever gets into the GitHub account still can't hand Freepads an update of their own.
#
#   .\tools\release-key.ps1 -New
#       Makes the key (ECDSA P-256). It is kept in %LOCALAPPDATA%\Freepad release\release-key.bin, encrypted for this
#       Windows account, and its public half goes into installer\release-key.txt, which every build carries.
#   .\tools\release-key.ps1 -Backup <file>
#       Writes the key out, unencrypted, for a password manager or a USB stick. Keep it away from this PC and GitHub.
#   .\tools\release-key.ps1 -Restore <file>
#       Takes it back from such a file, on a new PC or a new Windows account.
#   .\tools\release-key.ps1 -Sign <installer> -Version <x.y.z>
#       Writes <installer>.sig, which goes up with the installer as an asset of the release. build.ps1 does this for
#       every build with -Installer and -UpdateUrl.
#
# Without the key no update can be signed, and the Freepads out there would have to be updated by hand once, to a
# version with a new key. So keep the backup.
param([switch]$New, [string]$Backup, [string]$Restore, [string]$Sign, [string]$Version,
    [string]$KeyFile = "$env:LOCALAPPDATA\Freepad release\release-key.bin",
    [string]$PublicFile = "$PSScriptRoot\..\installer\release-key.txt")
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Security
$entropy = [System.Text.Encoding]::UTF8.GetBytes("Freepad release key")

# BCRYPT_ECCPRIVATE_BLOB: magic and length (8 bytes), then X, Y and d (32 bytes each); the public half is X and Y
function Get-PublicHalf([byte[]]$blob) { [Convert]::ToBase64String($blob, 8, 64) }
function Get-Published { if (Test-Path $PublicFile) { (Get-Content $PublicFile -TotalCount 1).Trim() } else { "" } }

function Read-Key {
    if (-not (Test-Path $KeyFile)) { throw "There's no release key on this PC. Make it with -New, or bring it back with -Restore <backup>." }
    $blob = [System.Security.Cryptography.ProtectedData]::Unprotect([System.IO.File]::ReadAllBytes($KeyFile), $entropy, [System.Security.Cryptography.DataProtectionScope]::CurrentUser)
    $published = Get-Published
    if ($published -and $published -ne (Get-PublicHalf $blob)) { throw "installer\release-key.txt isn't this key's public half." }
    return , $blob
}

function Save-Key([byte[]]$blob) {
    New-Item -ItemType Directory -Force (Split-Path $KeyFile) | Out-Null
    $sealed = [System.Security.Cryptography.ProtectedData]::Protect($blob, $entropy, [System.Security.Cryptography.DataProtectionScope]::CurrentUser)
    [System.IO.File]::WriteAllBytes($KeyFile, $sealed)
}

# exactly what is signed, in Updates::statement too
function Get-Statement([string]$v, [long]$size, [string]$sha256) {
    [System.Text.Encoding]::UTF8.GetBytes("Freepad update`nversion $v`nsize $size`nsha256 $($sha256.ToLower())`n")
}

if ($New) {
    if (Test-Path $KeyFile) { throw "There's a release key already ($KeyFile). Freepads built with it would no longer believe updates signed with a new one." }
    # on another PC the key is brought back, not made anew: Freepads out there know only the one whose half is published
    if (Get-Published) { throw "Freepad has a release key already (installer\release-key.txt). Bring it to this PC with: .\tools\release-key.ps1 -Restore <backup>" }
    $params = New-Object System.Security.Cryptography.CngKeyCreationParameters
    $params.ExportPolicy = [System.Security.Cryptography.CngExportPolicies]::AllowPlaintextExport  # so it can be backed up
    $params.KeyUsage = [System.Security.Cryptography.CngKeyUsages]::Signing
    # no name: a key that lives only in this process, not in Windows' key store ($null would arrive as "", a name)
    $key = [System.Security.Cryptography.CngKey]::Create([System.Security.Cryptography.CngAlgorithm]::ECDsaP256, [NullString]::Value, $params)
    $blob = $key.Export([System.Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
    $key.Dispose()
    Save-Key $blob
    [System.IO.File]::WriteAllText([System.IO.Path]::GetFullPath($PublicFile), (Get-PublicHalf $blob) + "`r`n", (New-Object System.Text.UTF8Encoding $false))
    "Release key made, in $KeyFile. Its public half is in installer\release-key.txt."
    "Back it up now: .\tools\release-key.ps1 -Backup <file on a USB stick>"
}
elseif ($Backup) {
    $blob = Read-Key
    $text = "Freepad release key. Whoever has it can make updates that every Freepad installs: keep it secret.`r`n" +
        "Bring it back with: .\tools\release-key.ps1 -Restore <this file>`r`n" +
        "public $(Get-PublicHalf $blob)`r`nprivate $([Convert]::ToBase64String($blob))`r`n"
    [System.IO.File]::WriteAllText([System.IO.Path]::GetFullPath($Backup), $text, (New-Object System.Text.UTF8Encoding $false))
    "The release key is in $Backup, unencrypted. Put it in a safe place and delete any other copy of that file."
}
elseif ($Restore) {
    $line = Get-Content $Restore | Where-Object { $_ -like "private *" } | Select-Object -First 1
    if (-not $line) { throw "$Restore isn't a backup of a release key." }
    $blob = [Convert]::FromBase64String($line.Substring(8).Trim())
    if ($blob.Length -ne 104) { throw "$Restore isn't a backup of a release key." }
    $published = Get-Published
    if ($published -and $published -ne (Get-PublicHalf $blob)) { throw "That backup isn't the key whose public half is in installer\release-key.txt." }
    if ((Test-Path $KeyFile) -and -not ((Get-PublicHalf (Read-Key)) -eq (Get-PublicHalf $blob))) { throw "There's another release key on this PC already ($KeyFile)." }
    Save-Key $blob
    "Release key brought back, in $KeyFile."
}
elseif ($Sign) {
    if (-not $Version) { throw "Say which version it is: -Version x.y.z" }
    $file = Get-Item $Sign
    $sha = (Get-FileHash $file.FullName -Algorithm SHA256).Hash
    $statement = Get-Statement $Version $file.Length $sha
    $key = [System.Security.Cryptography.CngKey]::Import((Read-Key), [System.Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
    $ecdsa = New-Object System.Security.Cryptography.ECDsaCng $key
    $ecdsa.HashAlgorithm = [System.Security.Cryptography.CngAlgorithm]::Sha256
    $signature = $ecdsa.SignData($statement)  # r and s, 32 bytes each
    if (-not $ecdsa.VerifyData($statement, $signature)) { throw "The signature doesn't check out." }
    $ecdsa.Dispose(); $key.Dispose()
    [System.IO.File]::WriteAllText("$($file.FullName).sig", [Convert]::ToBase64String($signature) + "`r`n", (New-Object System.Text.UTF8Encoding $false))
    "Signed: $($file.Name).sig (version $Version)"
}
else { Get-Content $PSCommandPath -TotalCount 17 | Select-Object -Skip 3 }

param([string]$Executable = (Join-Path $PSScriptRoot '..\build\SoundDivider.exe'),
      [string]$Store = (Join-Path $PSScriptRoot '..\updates'))
$ErrorActionPreference = 'Stop'
$exe = Get-Item -LiteralPath $Executable
$info = $exe.VersionInfo
if ($info.ProductName -ne 'Sound Divider' -or $info.ProductVersion -notmatch '^\d+\.\d+\.\d+$') {
    throw 'Expected a versioned Sound Divider executable.'
}
$version = $info.ProductVersion
$provider = [Security.Cryptography.CngProvider]::MicrosoftSoftwareKeyStorageProvider
$key = [Security.Cryptography.CngKey]::Open('SoundDivider.Update.Stable.P256', $provider)
$signer = [Security.Cryptography.ECDsaCng]::new($key)
$sha = [Security.Cryptography.SHA256]::Create()
$storeDir = [IO.Directory]::CreateDirectory($Store).FullName
$lock = [IO.File]::Open((Join-Path $storeDir 'publish.lock'), 'OpenOrCreate', 'ReadWrite', 'None')
$temp = Join-Path $storeDir ([Guid]::NewGuid().ToString('N') + '.tmp')
$manifest = Join-Path $storeDir 'manifest'
try {
    $pub = $key.Export([Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
    $pin = [IO.File]::ReadAllBytes((Join-Path $PSScriptRoot 'publisher.pub'))
    if ([Convert]::ToBase64String($pub) -ne [Convert]::ToBase64String($pin)) { throw 'Signing key mismatch.' }
    [IO.File]::Copy($exe.FullName, $temp)
    $hash = (Get-FileHash -LiteralPath $temp -Algorithm SHA256).Hash.ToLowerInvariant()
    if (Test-Path -LiteralPath $manifest) {
        $old = [IO.File]::ReadAllLines($manifest)
        if ([version]$old[1] -gt [version]$version -or ($old[1] -eq $version -and $hash -ne $old[2])) {
            throw 'Increment the application version before publishing a different build.'
        }
    }
    $package = Join-Path $storeDir ($hash + '.exe')
    if ([IO.File]::Exists($package)) {
        if ((Get-FileHash -LiteralPath $package).Hash -ne $hash) { throw 'Stored package hash mismatch.' }
        [IO.File]::Delete($temp)
    } else { [IO.File]::Move($temp,$package) }
    $payload = "SoundDivider/windows-x64/stable`n$version`n$hash`n"
    $signature = $signer.SignHash($sha.ComputeHash([Text.Encoding]::ASCII.GetBytes($payload)))
    $hex = [BitConverter]::ToString($signature).Replace('-', '').ToLowerInvariant()
    [IO.File]::WriteAllText($temp, "$payload$hex`n", [Text.Encoding]::ASCII)
    if ([IO.File]::Exists($manifest)) { [IO.File]::Replace($temp,$manifest,[NullString]::Value) }
    else { [IO.File]::Move($temp,$manifest) }
    Write-Output "Published $version ($hash) to $storeDir"
} finally {
    if ([IO.File]::Exists($temp)) { [IO.File]::Delete($temp) }
    $lock.Dispose()
    $signer.Dispose()
    $key.Dispose()
    $sha.Dispose()
}

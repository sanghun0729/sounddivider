param([string]$Executable = (Join-Path $PSScriptRoot '..\build\SoundDivider.exe'),
      [string]$Store = (Join-Path $PSScriptRoot '..\updates'),
      [string]$NotesFile,
      [string]$RetryNotice)
$ErrorActionPreference = 'Stop'
$releaseTool = Join-Path $PSScriptRoot 'release.py'
$official = [IO.Path]::GetFullPath($Store).TrimEnd('\') -ieq [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\updates')).TrimEnd('\')
if ($RetryNotice) {
    if (!$official) { throw 'Announcement retries require the official deployment store.' }
    python $releaseTool retry $RetryNotice
    if ($LASTEXITCODE) { throw 'Announcement-only retry failed. See the recorded error above.' }
    return
}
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
    $payloadHash = $sha.ComputeHash([Text.Encoding]::ASCII.GetBytes($payload))
    # ECDSA signatures vary on each signing. Reuse the exact bytes across publishing retries.
    $signed = Join-Path $storeDir ($hash + '.manifest')
    if (![IO.File]::Exists($signed)) {
        $signature = $signer.SignHash($payloadHash)
        $hex = [BitConverter]::ToString($signature).Replace('-', '').ToLowerInvariant()
        [IO.File]::WriteAllText($temp, "$payload$hex`n", [Text.Encoding]::ASCII)
        [IO.File]::Move($temp,$signed)
    }
    $signedText = [IO.File]::ReadAllText($signed)
    if ($signedText -cnotmatch ('\A' + [regex]::Escape($payload) + '([0-9a-f]{128})\n\z')) { throw 'Invalid stored manifest.' }
    $hex = $Matches[1]
    [byte[]]$signature = for ($i=0; $i -lt $hex.Length; $i+=2) { [Convert]::ToByte($hex.Substring($i,2),16) }
    if (!$signer.VerifyHash($payloadHash,$signature)) { throw 'Invalid stored manifest signature.' }
    if ($official) {
        $stageArgs = @($releaseTool,'stage',$version,'--hash',$hash,'--buildinfo',[IO.Path]::ChangeExtension($exe.FullName,'.build.json'))
        if ($NotesFile) { $stageArgs += @('--notes',(Get-Item -LiteralPath $NotesFile).FullName) }
        python @stageArgs
        if ($LASTEXITCODE) { throw 'Official release staging failed. Discord was not called.' }
    }
    [IO.File]::Copy($signed,$temp)
    if ([IO.File]::Exists($manifest)) { [IO.File]::Replace($temp,$manifest,[NullString]::Value) }
    else { [IO.File]::Move($temp,$manifest) }
    Write-Output "Published $version ($hash) to $storeDir"
    if ($official) {
        python $releaseTool complete $version
        if ($LASTEXITCODE) { throw 'Post-publication verification or announcement failed. See the status above.' }
    }
} finally {
    if ([IO.File]::Exists($temp)) { [IO.File]::Delete($temp) }
    $lock.Dispose()
    $signer.Dispose()
    $key.Dispose()
    $sha.Dispose()
}

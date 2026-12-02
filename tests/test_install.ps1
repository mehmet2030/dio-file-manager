# Local installer checks. Require an isolated TEMP, and mock the network, shortcut and all app starts.
$ErrorActionPreference = 'Stop'
$installer = Join-Path (Split-Path -Parent $PSScriptRoot) 'install.ps1'
$work = Join-Path ([IO.Path]::GetTempPath()) ('dfm-install-test-' + [Guid]::NewGuid().ToString('N'))
$downloadPaths = [Collections.Generic.List[string]]::new()
$bytes = [byte[]]::new(64)
$bytes[0] = 77
$bytes[1] = 90
$originalLocal = $env:LOCALAPPDATA
$originalDefault = $env:DFM_INSTALL_DEFAULT

function Assert($condition, $message) {
    if (-not $condition) { throw $message }
}

function Invoke-WebRequest {
    param([switch]$UseBasicParsing, $Uri, $OutFile)
    Assert ($Uri -eq 'https://github.com/omid3098/dio-file-manager/releases/latest/download/dio-file-manager.exe') "Unexpected download $Uri"
    Assert ($OutFile.StartsWith($work + [IO.Path]::DirectorySeparatorChar)) "Unexpected destination $OutFile"
    $downloadPaths.Add($OutFile)
    if ($case -eq 'invalid-download') {
        [IO.File]::WriteAllText($OutFile, 'not an executable')
        return
    }
    [IO.File]::WriteAllBytes($OutFile, $bytes)
    if ($case -eq 'download-error') { throw 'injected download failure' }
}

function New-Object {
    param($ComObject)
    Assert ($ComObject -eq 'WScript.Shell') "Unexpected COM object $ComObject"
    $shell = [pscustomobject]@{}
    $shell | Add-Member ScriptMethod CreateShortcut {
        param($path)
        Assert ((Split-Path -Leaf $path) -eq 'Dio File Manager.lnk') "Unexpected shortcut $path"
        $shortcut = [pscustomobject]@{ TargetPath = ''; WorkingDirectory = ''; IconLocation = '' }
        $shortcut | Add-Member ScriptMethod Save {
            Assert ($this.TargetPath -eq $exe -and $this.WorkingDirectory -eq $dir) 'Shortcut does not point to the installed app'
            $record.ShortcutSaved = $true
        }
        return $shortcut
    }
    return $shell
}

function Invoke-AppMock {
    param($FilePath, [string[]]$ArgumentList, [switch]$PassThru, $WindowStyle, [switch]$NoNewWindow)
    Assert ($FilePath -eq $exe -and [IO.File]::Exists($FilePath)) "Unexpected executable $FilePath"
    Assert $record.ShortcutSaved 'The app ran before the shortcut was saved'
    if ($ArgumentList) {
        Assert ($PassThru -and $WindowStyle -eq 'Hidden') 'A CLI process must be hidden and waited on'
        $record.Calls += ($ArgumentList -join ' ')
        $result = [pscustomobject]@{ ExitCode = 0 }
        $result | Add-Member ScriptMethod WaitForExit {}
        if ($ArgumentList[-1] -eq 'status') { $result.ExitCode = $status }
        return $result
    }
    Assert ($NoNewWindow -and -not $PassThru -and -not $WindowStyle) 'The app must open visibly without a new console'
    $record.Calls += 'open'
}
Set-Alias -Name 'Start-Process' -Value Invoke-AppMock

function Move-Item {
    param($LiteralPath, $Destination)
    if ($case -eq 'move-error' -and [IO.File]::Exists($LiteralPath) -and $LiteralPath -like '*.download-*') {
        Assert (-not [IO.File]::Exists($Destination)) 'The test needs the old executable to have been moved aside'
        throw 'injected final move failure'
    }
    Microsoft.PowerShell.Management\Move-Item -LiteralPath $LiteralPath -Destination $Destination
}

function Check-Install($case, $expected, $status = 10, [switch]$Existing) {
    $env:LOCALAPPDATA = Join-Path $work $case
    $env:DFM_INSTALL_DEFAULT = if ($case -eq 'env-opt-in') { '1' } else { '' }
    $dir = Join-Path $env:LOCALAPPDATA 'Programs\Dio File Manager'
    $exe = Join-Path $dir 'dio-file-manager.exe'
    $record = @{ Calls = @(); ShortcutSaved = $false }
    if ($Existing) {
        [IO.Directory]::CreateDirectory($dir) | Out-Null
        [IO.File]::WriteAllText($exe, 'old bytes')
    }
    $failure = $null
    try {
        if ($case -eq 'switch-opt-in') { & $installer -Default }
        else { Get-Content -Raw -LiteralPath $installer | Invoke-Expression }
    } catch { $failure = $_ }
    if ($case -eq 'move-error') {
        Assert ("$failure" -like '*injected final move failure*') "$case returned $failure"
        Assert ([IO.File]::ReadAllText($exe) -eq 'old bytes') 'The old executable was not restored'
    } elseif ($case -eq 'download-error') {
        Assert ("$failure" -like '*injected download failure*') "$case returned $failure"
        Assert (-not [IO.File]::Exists($exe)) 'The partial download was installed'
    } elseif ($case -eq 'invalid-download') {
        Assert ("$failure" -like '*not a Windows executable*') "$case returned $failure"
        Assert (-not [IO.File]::Exists($exe)) 'The invalid download was installed'
    } else {
        if ($failure) { throw $failure }
        Assert ([Convert]::ToBase64String([IO.File]::ReadAllBytes($exe)) -eq [Convert]::ToBase64String($bytes)) 'Installed bytes differ'
    }
    Assert (($record.Calls -join ',') -eq $expected) "Unexpected process calls for $case ($($record.Calls))"
    Assert (-not (Get-ChildItem -LiteralPath $dir -File | Where-Object Name -ne 'dio-file-manager.exe')) "Temporary files remain for $case"
    Write-Output "PASS $case"
}

try {
    Check-Install fresh 'open'
    Check-Install fresh-again 'open'
    Assert ((@($downloadPaths | ForEach-Object { Split-Path -Leaf $_ } | Select-Object -Unique)).Count -eq 2) 'Download filenames were reused'
    Check-Install update-off '--default-fm status,open' -Existing
    Check-Install update-on '--default-fm status,--default-fm on,open' -Status 0 -Existing
    Check-Install switch-opt-in '--default-fm on,open'
    Check-Install env-opt-in '--default-fm on,open'
    Check-Install download-error ''
    Check-Install invalid-download ''
    Check-Install move-error '' -Existing
} finally {
    $env:LOCALAPPDATA = $originalLocal
    $env:DFM_INSTALL_DEFAULT = $originalDefault
}

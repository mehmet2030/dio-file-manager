# Local installer checks. The pipe test launches a windowless GUI fixture.
param([switch]$PipeChild)

$ErrorActionPreference = 'Stop'
$installer = Join-Path (Split-Path -Parent $PSScriptRoot) 'install.ps1'
$work = Join-Path ([IO.Path]::GetTempPath()) ('dfm-install-test-' + [Guid]::NewGuid().ToString('N'))
$downloadPaths = [Collections.Generic.List[string]]::new()
$bytes = [byte[]]::new(256)
$bytes[0] = 77
$bytes[1] = 90
$bytes[60] = 64
$bytes[64] = 80
$bytes[65] = 69
$bytes[68] = 0x64
$bytes[69] = 0x86
$bytes[84] = 70
$bytes[86] = 2
$bytes[88] = 0x0b
$bytes[89] = 2
$bytes[156] = 2
$originalLocal = $env:LOCALAPPDATA
$originalDefault = $env:DFM_INSTALL_DEFAULT

function Assert($condition, $message) {
    if (-not $condition) { throw $message }
}

function Invoke-WebRequest {
    param([switch]$UseBasicParsing, $Uri, $OutFile)
    Assert ($Uri -eq 'https://github.com/omid3098/dio-file-manager/releases/latest/download/dio-file-manager.exe') "Unexpected download $Uri"
    if ($PipeChild) {
        [IO.File]::Copy($env:DFM_PIPE_FIXTURE, $OutFile)
        return
    }
    Assert ($OutFile.StartsWith($work + [IO.Path]::DirectorySeparatorChar)) "Unexpected destination $OutFile"
    $downloadPaths.Add($OutFile)
    if ($case -eq 'invalid-download') {
        [IO.File]::WriteAllText($OutFile, 'not an executable')
        return
    }
    if ($case -eq 'truncated-download') { [IO.File]::WriteAllBytes($OutFile, $bytes[0..63]) }
    else { [IO.File]::WriteAllBytes($OutFile, $bytes) }
    if ($case -eq 'download-error') { throw 'injected download failure' }
}

function New-Object {
    param($ComObject, $TypeName)
    if ($TypeName -eq 'Diagnostics.Process') {
        if ($PipeChild) { return Microsoft.PowerShell.Utility\New-Object -TypeName $TypeName }
        $process = [pscustomobject]@{ StartInfo = [Diagnostics.ProcessStartInfo]::new() }
        $process | Add-Member ScriptMethod Start {
            Assert $this.StartInfo.UseShellExecute 'The app needs a detached shell launch'
            Invoke-AppMock -FilePath $this.StartInfo.FileName -WorkingDirectory $this.StartInfo.WorkingDirectory
            return $true
        }
        $process | Add-Member ScriptMethod Dispose {}
        return $process
    }
    Assert ($ComObject -eq 'WScript.Shell') "Unexpected COM object $ComObject"
    $shell = [pscustomobject]@{}
    $shell | Add-Member ScriptMethod CreateShortcut {
        param($path)
        Assert ((Split-Path -Leaf $path) -eq 'Dio File Manager.lnk') "Unexpected shortcut $path"
        $shortcut = [pscustomobject]@{ TargetPath = ''; WorkingDirectory = ''; IconLocation = '' }
        $shortcut | Add-Member ScriptMethod Save {
            Assert ($this.TargetPath -eq $exe -and $this.WorkingDirectory -eq $dir) 'Shortcut does not point to the installed app'
            if (-not $PipeChild) { $record.ShortcutSaved = $true }
        }
        return $shortcut
    }
    return $shell
}

function Invoke-AppMock {
    param($FilePath, $WorkingDirectory, [string[]]$ArgumentList, [switch]$PassThru, $WindowStyle, [switch]$NoNewWindow)
    Assert ($FilePath -eq $exe -and [IO.File]::Exists($FilePath)) "Unexpected executable $FilePath"
    Assert ($WorkingDirectory -eq $dir -and -not $NoNewWindow) 'The app needs the install working directory and detached pipes'
    if ($ArgumentList) {
        Assert $record.ShortcutSaved 'The CLI ran before the shortcut was saved'
        Assert ($PassThru -and $WindowStyle -eq 'Hidden') 'A CLI process must be hidden and waited on'
        $record.Calls += ($ArgumentList -join ' ')
        $result = [pscustomobject]@{ ExitCode = 0 }
        $result | Add-Member ScriptMethod WaitForExit {}
        return $result
    }
    Assert (-not $PassThru -and -not $WindowStyle) 'The app must open visibly'
    Assert-Gate $false
    if ($Existing) {
        Assert ([IO.File]::ReadAllText("$exe.old-$PID.exe") -eq 'old bytes') 'The backup was discarded before launch'
    }
    $record.Calls += 'open'
    if ($case -eq 'launch-error') { throw 'injected process creation failure' }
}

function Assert-Gate([bool]$available) {
    # A mutex is reentrant on the owning thread, so probe from another runspace.
    $probe = [powershell]::Create()
    try {
        $null = $probe.AddScript({
            param($name)
            $other = [Threading.Mutex]::OpenExisting($name)
            try {
                try {
                    $free = $other.WaitOne(0)
                    if ($free) { $other.ReleaseMutex() }
                    $free
                } catch [Threading.AbandonedMutexException] {
                    $other.ReleaseMutex()
                    throw 'The installer abandoned its mutex'
                }
            } finally { $other.Dispose() }
        }).AddArgument($gateName)
        $result = $probe.Invoke()
        Assert ($result.Count -eq 1 -and $result[0] -eq $available) "Swap gate availability should be $available. $($probe.Streams.Error)"
    } finally { $probe.Dispose() }
}

function Move-Item {
    param($LiteralPath, $Destination)
    if (-not $PipeChild) {
        Assert-Gate $false
        if ($LiteralPath -eq $exe -and $Destination -ne "$exe.old-$PID.exe" -and $case -ne 'launch-error') {
            throw 'Unrecognized backup name'
        }
    }
    if ($case -eq 'move-error' -and [IO.File]::Exists($LiteralPath) -and $LiteralPath -like '*.download-*') {
        Assert (-not [IO.File]::Exists($Destination)) 'The test needs the old executable to have been moved aside'
        throw 'injected final move failure'
    }
    Microsoft.PowerShell.Management\Move-Item -LiteralPath $LiteralPath -Destination $Destination
}

function Check-Install($case, $expected, [switch]$Existing) {
    $env:LOCALAPPDATA = Join-Path $work $case
    $env:DFM_INSTALL_DEFAULT = if ($case -eq 'env-opt-in') { '1' } else { '' }
    $dir = Join-Path $env:LOCALAPPDATA 'Programs\Dio File Manager'
    $exe = Join-Path $dir 'dio-file-manager.exe'
    $record = @{ Calls = @(); ShortcutSaved = $false }
    $hash = [bigint]::Parse('14695981039346656037')
    $modulus = [bigint][uint64]::MaxValue + 1
    foreach ($number in [int[]]$exe.ToLowerInvariant().ToCharArray()) {
        $hash = (($hash -bxor $number) * 1099511628211L) % $modulus
    }
    $gateName = 'Local\DioFmUpdate_{0:x16}' -f [uint64]$hash
    $observer = [Threading.Mutex]::new($false, $gateName)
    if ($Existing) {
        [IO.Directory]::CreateDirectory($dir) | Out-Null
        [IO.File]::WriteAllText($exe, 'old bytes')
        if ($case -eq 'update') { [IO.File]::WriteAllText((Join-Path $dir 'dio-file-manager.old-stale.exe'), 'stale') }
    }
    if ($case -eq 'readonly-iex') { Set-Variable -Name Default -Value $true -Option ReadOnly }
    $failure = $null
    try {
        if ($case -eq 'switch-opt-in') { & $installer -Default }
        else { Get-Content -Raw -LiteralPath $installer | Invoke-Expression }
    } catch { $failure = $_ }
    finally {
        try { Assert-Gate $true }
        finally { $observer.Dispose() }
    }
    if ($case -eq 'move-error') {
        Assert ("$failure" -like '*injected final move failure*') "$case returned $failure"
        Assert ([IO.File]::ReadAllText($exe) -eq 'old bytes') 'The old executable was not restored'
    } elseif ($case -eq 'download-error') {
        Assert ("$failure" -like '*injected download failure*') "$case returned $failure"
        Assert (-not [IO.File]::Exists($exe)) 'The partial download was installed'
    } elseif ($case -eq 'invalid-download') {
        Assert ("$failure" -like '*not a Windows executable*') "$case returned $failure"
        Assert (-not [IO.File]::Exists($exe)) 'The invalid download was installed'
    } elseif ($case -eq 'truncated-download' -or $case -eq 'launch-error') {
        $message = if ($case -eq 'truncated-download') { '*not a Windows executable*' } else { '*injected process creation failure*' }
        Assert ("$failure" -like $message) "$case returned $failure"
        Assert ([IO.File]::ReadAllText($exe) -eq 'old bytes') 'The old executable was not preserved'
    } else {
        if ($failure) { throw $failure }
        Assert $record.ShortcutSaved 'The Start menu shortcut was not saved'
        Assert ([Convert]::ToBase64String([IO.File]::ReadAllBytes($exe)) -eq [Convert]::ToBase64String($bytes)) 'Installed bytes differ'
    }
    Assert (($record.Calls -join ',') -eq $expected) "Unexpected process calls for $case ($($record.Calls))"
    Assert (-not (Get-ChildItem -LiteralPath $dir -File | Where-Object Name -ne 'dio-file-manager.exe')) "Temporary files remain for $case"
    Write-Output "PASS $case"
}

if ($PipeChild) {
    & $installer
    exit
}

function Check-DetachedLaunch {
    [IO.Directory]::CreateDirectory($work) | Out-Null
    $source = Join-Path $work 'fixture.cs'
    $fixture = Join-Path $work 'fixture.exe'
    $ready = 'fixture.pid'
    @'
using System.Diagnostics;
using System.IO;
using System.Threading;
class Fixture {
    static void Main() {
        File.WriteAllText("fixture.pid", Process.GetCurrentProcess().Id.ToString());
        Thread.Sleep(20000);
    }
}
'@ | Set-Content -LiteralPath $source
    $compiler = "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
    & $compiler /nologo /target:winexe /platform:x64 "/out:$fixture" $source
    Assert ($LASTEXITCODE -eq 0) 'Could not build the windowless GUI fixture'

    $start = [Diagnostics.ProcessStartInfo]::new()
    $start.FileName = (Get-Process -Id $PID).Path
    $start.Arguments = '-NoProfile -NonInteractive -File "' + $PSCommandPath + '" -PipeChild'
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $start.WorkingDirectory = $work
    $start.EnvironmentVariables['LOCALAPPDATA'] = Join-Path $work 'pipes'
    $start.EnvironmentVariables['DFM_PIPE_FIXTURE'] = $fixture
    $start.EnvironmentVariables.Remove('DFM_INSTALL_DEFAULT')
    $pidFile = Join-Path $start.EnvironmentVariables['LOCALAPPDATA'] "Programs\Dio File Manager\$ready"
    $caller = [Diagnostics.Process]::Start($start)
    try {
        $stdout = $caller.StandardOutput.ReadToEndAsync()
        $stderr = $caller.StandardError.ReadToEndAsync()
        Assert ($caller.WaitForExit(10000)) 'The installer waited for the GUI to exit'
        Assert ($stdout.Wait(2000) -and $stderr.Wait(2000)) 'The app kept the installer stdout or stderr pipe open'
        Assert ($caller.ExitCode -eq 0) "Installer subprocess failed. $($stderr.Result)"
        for ($i = 0; $i -lt 40 -and -not [IO.File]::Exists($pidFile); $i++) { Start-Sleep -Milliseconds 50 }
        Assert ([IO.File]::Exists($pidFile)) 'The app did not start in its install folder'
        $app = Get-Process -Id ([int][IO.File]::ReadAllText($pidFile))
        Assert (-not $app.HasExited) 'The app exited before the caller received EOF'
        Write-Output 'PASS detached-launch'
    } finally {
        if (-not $caller.HasExited) { $caller.Kill() }
        $caller.Dispose()
        if ([IO.File]::Exists($pidFile)) {
            $app = Get-Process -Id ([int][IO.File]::ReadAllText($pidFile)) -ErrorAction SilentlyContinue
            if ($app -and $app.Path -eq (Join-Path (Split-Path -Parent $pidFile) 'dio-file-manager.exe')) {
                $app.Kill()
                $null = $app.WaitForExit(5000)
            }
        }
    }
}

Set-Alias -Name 'Start-Process' -Value Invoke-AppMock
try {
    Check-Install fresh 'open'
    Check-Install fresh-again 'open'
    Assert ((@($downloadPaths | ForEach-Object { Split-Path -Leaf $_ } | Select-Object -Unique)).Count -eq 2) 'Download filenames were reused'
    Check-Install update 'open' -Existing
    Check-Install readonly-iex 'open'
    Check-Install switch-opt-in 'open,--default-fm on'
    Check-Install env-opt-in 'open,--default-fm on'
    Check-Install download-error ''
    Check-Install invalid-download ''
    Check-Install truncated-download '' -Existing
    Check-Install move-error '' -Existing
    Check-Install launch-error 'open' -Existing
    Check-DetachedLaunch
} finally {
    $env:LOCALAPPDATA = $originalLocal
    $env:DFM_INSTALL_DEFAULT = $originalDefault
}

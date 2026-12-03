# Local installer checks. The pipe test launches a windowless GUI fixture.
param([switch]$PipeChild, [string]$NativeProbe)

$ErrorActionPreference = 'Stop'
$installer = Join-Path (Split-Path -Parent $PSScriptRoot) 'install.ps1'
$exeUrl = 'https://github.com/mehmet2030/dio-file-manager/releases/latest/download/dio-file-manager.exe'
$sumsUrl = 'https://github.com/mehmet2030/dio-file-manager/releases/latest/download/SHA256SUMS.txt'
$script:expectedHash = $null   # SHA-256 of the bytes the mocked exe download served, for the sums file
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

function Get-Sha256Hex($path) {
    $sha = [Security.Cryptography.SHA256]::Create()
    $stream = [IO.File]::OpenRead($path)
    try { ([BitConverter]::ToString($sha.ComputeHash($stream)) -replace '-', '').ToLower() }
    finally { $stream.Dispose(); $sha.Dispose() }
}

function Invoke-WebRequest {
    param([switch]$UseBasicParsing, $Uri, $OutFile)
    if ($Uri -eq $sumsUrl) {
        # The installer downloads the checksum after the executable: serve the hash of what was served.
        $hash = if ($case -eq 'bad-checksum') { '0' * 64 } else { $script:expectedHash }
        Assert ($hash) 'The checksum file was requested before the executable'
        [IO.File]::WriteAllText($OutFile, "$hash  dio-file-manager.exe`n")
        return
    }
    Assert ($Uri -eq $exeUrl) "Unexpected download $Uri"
    if ($PipeChild) {
        if ($env:DFM_OVERLAP_WAIT_FILE) {
            for ($w = 0; $w -lt 200 -and -not [IO.File]::Exists($env:DFM_OVERLAP_WAIT_FILE); $w++) {
                Start-Sleep -Milliseconds 25
            }
        }
        [IO.File]::Copy($env:DFM_PIPE_FIXTURE, $OutFile)
        $script:expectedHash = Get-Sha256Hex $env:DFM_PIPE_FIXTURE
        return
    }
    Assert ($OutFile.StartsWith($work + [IO.Path]::DirectorySeparatorChar)) "Unexpected destination $OutFile"
    $downloadPaths.Add($OutFile)
    if ($case -in 'invalid-download', 'interrupted-invalid') {
        [IO.File]::WriteAllText($OutFile, 'not an executable')
        $script:expectedHash = Get-Sha256Hex $OutFile
        return
    }
    if ($case -eq 'truncated-download') { [IO.File]::WriteAllBytes($OutFile, $bytes) }
    elseif ($case -eq 'startup-error') { [IO.File]::Copy($crashFixture, $OutFile) }
    else { [IO.File]::Copy($fixture, $OutFile) }
    $script:expectedHash = Get-Sha256Hex $OutFile
    if ($case -eq 'download-error') { throw 'injected download failure' }
}

function New-Object {
    param($ComObject, $TypeName)
    if ($TypeName -eq 'Diagnostics.Process') {
        if ($PipeChild -or $case -eq 'startup-error') { return Microsoft.PowerShell.Utility\New-Object -TypeName $TypeName }
        $process = [pscustomobject]@{ StartInfo = [Diagnostics.ProcessStartInfo]::new(); ExitCode = 0 }
        $process | Add-Member ScriptMethod Start {
            Assert $this.StartInfo.UseShellExecute 'The app needs a detached shell launch'
            Invoke-AppMock -FilePath $this.StartInfo.FileName -WorkingDirectory $this.StartInfo.WorkingDirectory
            return $true
        }
        $process | Add-Member ScriptMethod WaitForExit {
            param($timeout)
            Assert ($timeout -eq 300) 'Startup checks must only wait briefly'
            return $case -eq 'clean-handoff'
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
    Assert-Gate $true $gateName
    Assert-Gate $false $installGateName
    if ($Existing -and $record.Calls.Count -eq 0) {
        Assert ([IO.File]::ReadAllText("$exe.old-$PID.exe") -eq 'old bytes') 'The backup was discarded before launch'
        if ($case -eq 'repeated') {
            $record.Lock = [IO.File]::Open("$exe.old-$PID.exe", 'Open', 'Read', 'Read')
        }
    }
    if ($case -eq 'repeated' -and $record.Calls.Count -eq 1) {
        $retry = @(Get-ChildItem -LiteralPath $dir -Filter 'dio-file-manager.exe.old-*.exe' | Where-Object Name -ne "dio-file-manager.exe.old-$PID.exe")
        Assert ($retry.Count -eq 1 -and $retry[0].Name -match '\.old-([1-9][0-9]*)\.exe$') 'The second swap did not choose a compatible backup'
        Assert (-not (Get-Process -Id $Matches[1] -ErrorAction SilentlyContinue)) 'The retry backup ID belongs to a live process'
        Assert ([IO.File]::ReadAllText("$exe.old-$PID.exe") -eq 'old bytes') 'The second swap overwrote the first backup'
    }
    $record.Calls += 'open'
    if ($case -in 'launch-error', 'interrupted-launch') { throw 'injected process creation failure' }
}

function Assert-Gate([bool]$available, [string]$mutexName = $gateName) {
    if ($NativeProbe -and $case -eq 'accented-profile' -and $mutexName -eq $gateName) {
        $start = [Diagnostics.ProcessStartInfo]::new($NativeProbe, '--swap-gate "' + $exe + '"')
        $start.UseShellExecute = $false
        $start.CreateNoWindow = $true
        $native = [Diagnostics.Process]::Start($start)
        try {
            Assert ($native.WaitForExit(5000)) 'The native gate probe timed out'
            Assert ($native.ExitCode -eq [int](-not $available)) 'The native and installer swap gates differ'
        } finally { $native.Dispose() }
    }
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
        }).AddArgument($mutexName)
        $result = $probe.Invoke()
        Assert ($result.Count -eq 1 -and $result[0] -eq $available) "Gate $mutexName availability should be $available. $($probe.Streams.Error)"
    } finally { $probe.Dispose() }
}

function Move-Item {
    param($LiteralPath, $Destination)
    if (-not $PipeChild) { Assert-Gate $false $gateName; Assert-Gate $false $installGateName }
    if ($case -eq 'move-error' -and [IO.File]::Exists($LiteralPath) -and $LiteralPath -like '*.download-*') {
        Assert (-not [IO.File]::Exists($Destination)) 'The test needs the old executable to have been moved aside'
        throw 'injected final move failure'
    }
    Microsoft.PowerShell.Management\Move-Item -LiteralPath $LiteralPath -Destination $Destination
}

function Check-Install($case, $expected, [switch]$Existing) {
    $env:LOCALAPPDATA = if ($case -eq 'accented-profile') { Join-Path $work ("Users\" + [char]0xC9 + 'lodie\AppData\Local') }
                        else { Join-Path $work $case }
    $env:DFM_INSTALL_DEFAULT = if ($case -eq 'env-opt-in') { '1' } else { '' }
    $dir = Join-Path $env:LOCALAPPDATA 'Programs\Dio File Manager'
    $exe = Join-Path $dir 'dio-file-manager.exe'
    $record = @{ Calls = @(); ShortcutSaved = $false; Lock = $null }
    $kept = @()
    $hash = [bigint]::Parse('14695981039346656037')
    $modulus = [bigint][uint64]::MaxValue + 1
    $asciiLower = [regex]::Replace($exe, '[A-Z]', [Text.RegularExpressions.MatchEvaluator]{ param($m) $m.Value.ToLowerInvariant() })
    foreach ($number in [int[]]$asciiLower.ToCharArray()) {
        $hash = (($hash -bxor $number) * 1099511628211L) % $modulus
    }
    $gateName = 'Local\DioFmUpdate_{0:x16}' -f [uint64]$hash
    $installGateName = 'Local\DioFmInstall_{0:x16}' -f [uint64]$hash
    $observer = [Threading.Mutex]::new($false, $gateName)
    $installObserver = [Threading.Mutex]::new($false, $installGateName)
    if ($Existing) {
        [IO.Directory]::CreateDirectory($dir) | Out-Null
        if ($case -eq 'startup-error') { [IO.File]::Copy($fixture, $exe) }
        else { [IO.File]::WriteAllText($exe, 'old bytes') }
        if ($case -eq 'update') {
            $kept = @('dio-file-manager-custom.old.exe', 'dio-file-manager.portable.old-known-good.exe',
                      'dio-file-manager.old.exe', 'dio-file-manager.exe.old-+123.exe')
            foreach ($name in $kept) { [IO.File]::WriteAllText((Join-Path $dir $name), $name) }
            [IO.File]::WriteAllText("$exe.old-123.exe", 'legacy backup')
            [IO.File]::WriteAllText("$exe.old.123.2.exe", 'installer backup')
        }
    }
    if ($case -like 'interrupted-*') {
        [IO.Directory]::CreateDirectory($dir) | Out-Null
        $older = [IO.File]::ReadAllBytes($fixture)
        $rollback = $older + [byte]200
        $zeroImage = [byte[]]$older.Clone()
        $peOff = [BitConverter]::ToUInt32($zeroImage, 60)
        for ($k = 0; $k -lt 4; $k++) { $zeroImage[$peOff + 80 + $k] = 0 }
        $subPage = [byte[]]$older.Clone()
        [Array]::Copy([BitConverter]::GetBytes([uint32]2048), 0, $subPage, $peOff + 56, 4)
        [Array]::Copy([BitConverter]::GetBytes([uint32]512), 0, $subPage, $peOff + 60, 4)
        [IO.File]::WriteAllBytes("$exe.old.123.exe", $older)
        [IO.File]::WriteAllBytes("$exe.old.123.2.exe", $rollback)
        [IO.File]::WriteAllBytes("$exe.old.123.3.exe", $bytes)
        [IO.File]::WriteAllBytes("$exe.old.123.4.exe", $zeroImage)
        [IO.File]::WriteAllBytes("$exe.old.123.5.exe", $subPage)
        $now = [DateTime]::UtcNow
        [IO.File]::SetLastWriteTimeUtc("$exe.old.123.exe", $now.AddMinutes(-4))
        [IO.File]::SetLastWriteTimeUtc("$exe.old.123.2.exe", $now.AddMinutes(-3))
        [IO.File]::SetLastWriteTimeUtc("$exe.old.123.3.exe", $now.AddMinutes(-2))
        [IO.File]::SetLastWriteTimeUtc("$exe.old.123.4.exe", $now.AddMinutes(-1))
        [IO.File]::SetLastWriteTimeUtc("$exe.old.123.5.exe", $now)
        $kept = @((Split-Path -Leaf "$exe.old.123.exe"), (Split-Path -Leaf "$exe.old.123.3.exe"), (Split-Path -Leaf "$exe.old.123.4.exe"), (Split-Path -Leaf "$exe.old.123.5.exe"))
    }
    if ($case -eq 'readonly-iex') { Set-Variable -Name Default -Value $true -Option ReadOnly }
    $failure = $null
    try {
        if ($case -eq 'switch-opt-in') { & $installer -Default }
        else {
            Get-Content -Raw -LiteralPath $installer | Invoke-Expression
            if ($case -eq 'repeated') {
                Get-Content -Raw -LiteralPath $installer | Invoke-Expression
                $kept = @((Split-Path -Leaf "$exe.old-$PID.exe"))
            }
        }
    } catch { $failure = $_ }
    finally {
        try {
            Assert-Gate $true $gateName
            Assert-Gate $true $installGateName
        } finally {
            $observer.Dispose()
            $installObserver.Dispose()
            if ($record.Lock) { $record.Lock.Dispose() }
        }
    }
    if ($case -eq 'move-error') {
        Assert ("$failure" -like '*injected final move failure*') "$case returned $failure"
        Assert ([IO.File]::ReadAllText($exe) -eq 'old bytes') 'The old executable was not restored'
    } elseif ($case -eq 'startup-error') {
        Assert ("$failure" -like '*exited during startup (exit code 1)*') "$case returned $failure"
        Assert ([Convert]::ToBase64String([IO.File]::ReadAllBytes($exe)) -eq [Convert]::ToBase64String([IO.File]::ReadAllBytes($fixture))) 'The working executable was not restored after startup failure'
        Assert (-not $record.ShortcutSaved) 'A failed install published a shortcut'
    } elseif ($case -eq 'download-error') {
        Assert ("$failure" -like '*injected download failure*') "$case returned $failure"
        Assert (-not [IO.File]::Exists($exe)) 'The partial download was installed'
    } elseif ($case -eq 'bad-checksum') {
        Assert ("$failure" -like '*does not match the SHA-256 checksum*') "$case returned $failure"
        Assert (-not [IO.File]::Exists($exe)) 'The checksum-rejected download was installed'
    } elseif ($case -eq 'invalid-download') {
        Assert ("$failure" -like '*not a Windows executable*') "$case returned $failure"
        Assert (-not [IO.File]::Exists($exe)) 'The invalid download was installed'
    } elseif ($case -eq 'truncated-download' -or $case -eq 'launch-error') {
        $message = if ($case -eq 'truncated-download') { '*not a Windows executable*' } else { '*injected process creation failure*' }
        Assert ("$failure" -like $message) "$case returned $failure"
        Assert ([IO.File]::ReadAllText($exe) -eq 'old bytes') 'The old executable was not preserved'
    } elseif ($case -like 'interrupted-*') {
        $message = if ($case -eq 'interrupted-invalid') { '*not a Windows executable*' } else { '*injected process creation failure*' }
        Assert ("$failure" -like $message) "$case returned $failure"
        Assert ([Convert]::ToBase64String([IO.File]::ReadAllBytes($exe)) -eq [Convert]::ToBase64String($rollback)) 'The latest valid backup was not restored'
    } else {
        if ($failure) { throw $failure }
        Assert $record.ShortcutSaved 'The Start menu shortcut was not saved'
        Assert ([Convert]::ToBase64String([IO.File]::ReadAllBytes($exe)) -eq [Convert]::ToBase64String([IO.File]::ReadAllBytes($fixture))) 'Installed bytes differ'
    }
    Assert (($record.Calls -join ',') -eq $expected) "Unexpected process calls for $case ($($record.Calls))"
    $left = @(Get-ChildItem -LiteralPath $dir -File | Where-Object Name -ne 'dio-file-manager.exe')
    Assert ($left.Count -eq $kept.Count -and -not ($left | Where-Object Name -notin $kept)) "Unexpected backups for $case ($($left.Name))"
    if ($case -eq 'update') {
        foreach ($name in $kept) {
            Assert ([IO.File]::ReadAllText((Join-Path $dir $name)) -ceq $name) "The installer changed $name"
        }
    }
    Write-Output "PASS $case"
}

if ($PipeChild) {
    & $installer
    exit
}

$fixture = Join-Path $work 'fixture.exe'
$crashFixture = Join-Path $work 'crash-fixture.exe'
$slowCrashFixture = Join-Path $work 'slow-crash-fixture.exe'
function Build-Fixtures {
    [IO.Directory]::CreateDirectory($work) | Out-Null
    $source = Join-Path $work 'fixture.cs'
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
    @'
using System;
using System.Reflection;
using System.Threading;
class Fixture {
    static int Main() {
        string exe = Assembly.GetExecutingAssembly().Location.Replace('/', '\\');
        ulong h = 14695981039346656037UL;
        foreach (char ch in exe) {
            uint c = ch;
            if (c >= 65 && c <= 90) c += 32;
            h = (h ^ c) * 1099511628211UL;
        }
        using (var m = new Mutex(false, "Local\\DioFmUpdate_" + h.ToString("x16"))) {
            bool got = false;
            try { got = m.WaitOne(1000); } catch (AbandonedMutexException) { got = true; }
            if (!got) return 2;
            m.ReleaseMutex();
        }
        return 1;
    }
}
'@ | Set-Content -LiteralPath $source
    & $compiler /nologo /target:winexe /platform:x64 "/out:$crashFixture" $source
    Assert ($LASTEXITCODE -eq 0) 'Could not build the startup-failure fixture'
    @'
using System;
using System.IO;
using System.Reflection;
using System.Threading;
class Fixture {
    static int Main() {
        string exe = Assembly.GetExecutingAssembly().Location.Replace('/', '\\');
        ulong h = 14695981039346656037UL;
        foreach (char ch in exe) {
            uint c = ch;
            if (c >= 65 && c <= 90) c += 32;
            h = (h ^ c) * 1099511628211UL;
        }
        using (var m = new Mutex(false, "Local\\DioFmUpdate_" + h.ToString("x16"))) {
            bool got = false;
            try { got = m.WaitOne(1000); } catch (AbandonedMutexException) { got = true; }
            if (!got) return 2;
            m.ReleaseMutex();
        }
        File.WriteAllText("overlap-started.txt", "started");
        Thread.Sleep(180);
        return 1;
    }
}
'@ | Set-Content -LiteralPath $source
    & $compiler /nologo /target:winexe /platform:x64 "/out:$slowCrashFixture" $source
    Assert ($LASTEXITCODE -eq 0) 'Could not build the overlap-crash fixture'
}

function Check-DetachedLaunch {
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
    $pidFile = Join-Path $start.EnvironmentVariables['LOCALAPPDATA'] 'Programs\Dio File Manager\fixture.pid'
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

function Check-OverlappingInstall {
    $local = Join-Path $work 'overlap'
    $dir = Join-Path $local 'Programs\Dio File Manager'
    $exe = Join-Path $dir 'dio-file-manager.exe'
    $marker = Join-Path $dir 'overlap-started.txt'
    $pidFile = Join-Path $dir 'fixture.pid'
    [IO.Directory]::CreateDirectory($dir) | Out-Null
    [IO.File]::Copy($fixture, $exe, $true)

    $s1 = [Diagnostics.ProcessStartInfo]::new()
    $s1.FileName = (Get-Process -Id $PID).Path
    $s1.Arguments = '-NoProfile -NonInteractive -File "' + $PSCommandPath + '" -PipeChild'
    $s1.UseShellExecute = $false
    $s1.CreateNoWindow = $true
    $s1.RedirectStandardOutput = $true
    $s1.RedirectStandardError = $true
    $s1.WorkingDirectory = $work
    $s1.EnvironmentVariables['LOCALAPPDATA'] = $local
    $s1.EnvironmentVariables['DFM_PIPE_FIXTURE'] = $slowCrashFixture
    $s1.EnvironmentVariables.Remove('DFM_OVERLAP_WAIT_FILE')
    $s1.EnvironmentVariables.Remove('DFM_INSTALL_DEFAULT')

    $s2 = [Diagnostics.ProcessStartInfo]::new()
    $s2.FileName = $s1.FileName
    $s2.Arguments = $s1.Arguments
    $s2.UseShellExecute = $false
    $s2.CreateNoWindow = $true
    $s2.RedirectStandardOutput = $true
    $s2.RedirectStandardError = $true
    $s2.WorkingDirectory = $work
    $s2.EnvironmentVariables['LOCALAPPDATA'] = $local
    $s2.EnvironmentVariables['DFM_PIPE_FIXTURE'] = $fixture
    $s2.EnvironmentVariables['DFM_OVERLAP_WAIT_FILE'] = $marker
    $s2.EnvironmentVariables.Remove('DFM_INSTALL_DEFAULT')

    $p2 = [Diagnostics.Process]::Start($s2)
    $p1 = [Diagnostics.Process]::Start($s1)
    try {
        $e1 = $p1.StandardError.ReadToEndAsync()
        $e2 = $p2.StandardError.ReadToEndAsync()
        $o1 = $p1.StandardOutput.ReadToEndAsync()
        $o2 = $p2.StandardOutput.ReadToEndAsync()
        Assert ($p1.WaitForExit(15000) -and $p2.WaitForExit(15000)) 'Overlapping installers timed out'
        Assert ($e1.Wait(2000) -and $e2.Wait(2000) -and $o1.Wait(2000) -and $o2.Wait(2000)) 'Overlapping installer pipes stayed open'
        Assert ([IO.File]::Exists($marker)) 'First installer never reached startup verification window'
        Assert ($p1.ExitCode -ne 0 -and $e1.Result -like '*exited during startup (exit code 1)*' -and $e1.Result -notlike '*Could not roll back*') "First overlapping installer failed unexpectedly: $($e1.Result)"
        Assert ($p2.ExitCode -eq 0) "Second overlapping installer failed: $($e2.Result)"
        Assert ([IO.File]::Exists($exe)) 'Overlapping installs left the executable missing'
        Assert ([Convert]::ToBase64String([IO.File]::ReadAllBytes($exe)) -eq [Convert]::ToBase64String([IO.File]::ReadAllBytes($fixture))) 'Installed bytes after overlapping installs differ'
        $left = @(Get-ChildItem -LiteralPath $dir -Filter 'dio-file-manager.exe.old*' -File)
        Assert ($left.Count -eq 0) "Leftover backups after overlapping installs ($($left.Name))"
        Write-Output 'PASS overlapping-install'
    } finally {
        if (-not $p1.HasExited) { $p1.Kill() }
        if (-not $p2.HasExited) { $p2.Kill() }
        $p1.Dispose()
        $p2.Dispose()
        for ($i = 0; $i -lt 20 -and -not [IO.File]::Exists($pidFile); $i++) { Start-Sleep -Milliseconds 50 }
        if ([IO.File]::Exists($pidFile)) {
            $app = Get-Process -Id ([int][IO.File]::ReadAllText($pidFile)) -ErrorAction SilentlyContinue
            if ($app -and $app.Path -eq $exe) {
                $app.Kill()
                $null = $app.WaitForExit(5000)
            }
        }
    }
}

Set-Alias -Name 'Start-Process' -Value Invoke-AppMock
try {
    Build-Fixtures
    Check-Install fresh 'open'
    Check-Install fresh-again 'open'
    Assert ((@($downloadPaths | ForEach-Object { Split-Path -Leaf $_ } | Select-Object -Unique)).Count -eq 2) 'Download filenames were reused'
    Check-Install clean-handoff 'open'
    Check-Install update 'open' -Existing
    Check-Install accented-profile 'open'
    Check-Install repeated 'open,open' -Existing
    Check-Install readonly-iex 'open'
    Check-Install switch-opt-in 'open,--default-fm on'
    Check-Install env-opt-in 'open,--default-fm on'
    Check-Install download-error ''
    Check-Install bad-checksum ''
    Check-Install invalid-download ''
    Check-Install truncated-download '' -Existing
    Check-Install move-error '' -Existing
    Check-Install launch-error 'open' -Existing
    Check-Install startup-error '' -Existing
    Check-Install interrupted-invalid ''
    Check-Install interrupted-launch 'open'
    Check-DetachedLaunch
    Check-OverlappingInstall
} finally {
    $env:LOCALAPPDATA = $originalLocal
    $env:DFM_INSTALL_DEFAULT = $originalDefault
}

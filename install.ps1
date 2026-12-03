# Installs and opens Dio File Manager for the current Windows user. Run it again to update.
# This script never runs itself from the internet: download install.ps1 from a release and run the local copy.
#   https://github.com/mehmet2030/dio-file-manager/releases/latest/download/install.ps1
# Use -Default when running the script directly, or set DFM_INSTALL_DEFAULT=1 before running it to opt in.
# To give folders and Win+E back to Explorer:
#   & "$env:LOCALAPPDATA\Programs\Dio File Manager\dio-file-manager.exe" --default-fm off

& {
    param([switch]$Default)

    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'   # the progress bar slows the download in Windows PowerShell 5.1
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

    $url = 'https://github.com/mehmet2030/dio-file-manager/releases/latest/download/dio-file-manager.exe'
    $sumsUrl = 'https://github.com/mehmet2030/dio-file-manager/releases/latest/download/SHA256SUMS.txt'
    $dir = Join-Path $env:LOCALAPPDATA 'Programs\Dio File Manager'
    $exe = [IO.Path]::GetFullPath((Join-Path $dir 'dio-file-manager.exe'))
    $id = [Guid]::NewGuid().ToString('N')
    $new = "$exe.download-$id"
    $useDefault = $Default -or $env:DFM_INSTALL_DEFAULT -eq '1'

    function Assert-DfmExecutable($path) {
        $pe = [IO.BinaryReader]::new([IO.File]::OpenRead($path))
        try {
            $invalid = 'The downloaded file is not a Windows executable for x64.'
            $size = $pe.BaseStream.Length
            if ($size -lt 256 -or $pe.ReadUInt16() -ne 0x5a4d) { throw $invalid }
            $pe.BaseStream.Position = 60
            $offset = $pe.ReadUInt32()
            if ($offset -lt 64 -or $offset -gt ($size - 96)) { throw $invalid }
            $pe.BaseStream.Position = $offset
            if ($pe.ReadUInt32() -ne 0x4550 -or $pe.ReadUInt16() -ne 0x8664) { throw $invalid }
            $sections = $pe.ReadUInt16()
            $pe.BaseStream.Position = $offset + 20
            $optional = $pe.ReadUInt16()
            $flags = $pe.ReadUInt16()
            $table = [long]$offset + 24 + $optional
            if ($optional -lt 112 -or $sections -lt 1 -or $sections -gt 96 -or
                $table + 40 * $sections -gt $size -or
                ($flags -band 0x2002) -ne 2 -or $pe.ReadUInt16() -ne 0x20b) { throw $invalid }
            $pe.BaseStream.Position = $offset + 40
            $entry = $pe.ReadUInt32()
            $pe.BaseStream.Position = $offset + 56
            $secAlign = $pe.ReadUInt32()
            $fileAlign = $pe.ReadUInt32()
            $pe.BaseStream.Position = $offset + 80
            $imageSize = $pe.ReadUInt32()
            $headers = $pe.ReadUInt32()
            if ($headers -lt $table + 40 * $sections -or $headers -gt $size -or
                $fileAlign -lt 512 -or ($fileAlign -band ($fileAlign - 1)) -ne 0 -or
                $secAlign -lt $fileAlign -or ($secAlign -band ($secAlign - 1)) -ne 0 -or
                ($secAlign -lt 4096 -and $secAlign -ne $fileAlign) -or
                $imageSize -lt $headers -or ($imageSize % $secAlign) -ne 0 -or
                ($entry -and $entry -ge $imageSize)) { throw $invalid }
            $pe.BaseStream.Position = $offset + 92
            if ($pe.ReadUInt16() -ne 2) { throw $invalid }
            $pe.BaseStream.Position = $offset + 132
            $directories = $pe.ReadUInt32()
            if ($directories -gt 16 -or 112 + 8 * $directories -gt $optional) { throw $invalid }
            $entryFound = $false
            for ($i = 0; $i -lt $sections; $i++) {
                $pe.BaseStream.Position = $table + 40 * $i + 8
                $virtSize = $pe.ReadUInt32()
                $address = $pe.ReadUInt32()
                $rawSize = $pe.ReadUInt32()
                $rawStart = $pe.ReadUInt32()
                $span = if ($virtSize -gt $rawSize) { $virtSize } else { $rawSize }
                if ([long]$address + $span -gt $imageSize) { throw $invalid }
                if ($rawSize -and ($rawStart -lt $headers -or [long]$rawStart + $rawSize -gt $size)) { throw $invalid }
                $pe.BaseStream.Position += 12
                $sectionFlags = $pe.ReadUInt32()
                if ($rawSize -and ($sectionFlags -band 0x20000000) -and
                    (-not $entry -or ($entry -ge $address -and [long]$entry - $address -lt $rawSize))) {
                    $entryFound = $true
                }
            }
            if (-not $entryFound) { throw $invalid }
        } finally { $pe.Dispose() }
    }

    function Get-DfmHash($path) {
        $sha = [Security.Cryptography.SHA256]::Create()
        $stream = [IO.File]::OpenRead($path)
        try { [BitConverter]::ToString($sha.ComputeHash($stream)) }
        finally { $stream.Dispose(); $sha.Dispose() }
    }

    function Get-DfmBackups {
        Get-ChildItem -LiteralPath $dir -Filter 'dio-file-manager.exe.old*' -File -Force -ErrorAction SilentlyContinue |
            Where-Object {
                -not ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) -and
                $_.Name -match '\Adio-file-manager\.exe\.old(?:-[1-9][0-9]*|\.[1-9][0-9]*(?:\.[1-9][0-9]*)?)\.exe\z'
            }
    }

    New-Item -ItemType Directory -Force $dir | Out-Null
    Write-Host 'Downloading Dio File Manager...'
    try {
        $downloadError = $null
        $newHash = $null
        $sums = $null
        try {
            Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $new
            Assert-DfmExecutable $new
            $newHash = Get-DfmHash $new
            # The release publishes SHA256SUMS.txt beside the exe: the exe is installed only when its
            # hash matches the published line. A missing or mismatched checksum fails closed, like a bad download.
            $sums = "$new.sha256"
            Invoke-WebRequest -UseBasicParsing -Uri $sumsUrl -OutFile $sums
            $expected = $null
            foreach ($line in [IO.File]::ReadAllLines($sums)) {
                $parts = $line -split '\s+'
                if ($parts.Count -ge 2 -and $parts[1] -eq 'dio-file-manager.exe') { $expected = $parts[0]; break }
            }
            if (-not $expected -or ($newHash -replace '-', '').ToLower() -ne $expected.ToLower()) {
                throw 'The downloaded executable does not match the SHA-256 checksum published in SHA256SUMS.txt.'
            }
        } catch { $downloadError = $_ }

        # Match the shipped C-locale hash over UTF-16 code units.
        $hash = [bigint]::Parse('14695981039346656037')
        $mask = [bigint][uint64]::MaxValue
        foreach ($ch in $exe.Replace('/', '\').ToCharArray()) {
            $code = [int]$ch
            if ($code -ge 65 -and $code -le 90) { $code += 32 }
            $hash = (($hash -bxor $code) * 1099511628211L) -band $mask
        }
        $installGate = [Threading.Mutex]::new($false, ('Local\DioFmInstall_{0:x16}' -f [uint64]$hash))
        $gate = [Threading.Mutex]::new($false, ('Local\DioFmUpdate_{0:x16}' -f [uint64]$hash))
        $installLocked = $false
        $locked = $false
        try {
            try { $installLocked = $installGate.WaitOne(12000) }
            catch [Threading.AbandonedMutexException] { $installLocked = $true }
            if (-not $installLocked) { throw 'Another window is updating Dio File Manager. Try again.' }

            try { $locked = $gate.WaitOne(12000) }
            catch [Threading.AbandonedMutexException] { $locked = $true }
            if (-not $locked) { throw 'Another window is updating Dio File Manager. Try again.' }

            if (-not (Test-Path -LiteralPath $exe)) {
                foreach ($backup in (Get-DfmBackups | Sort-Object LastWriteTimeUtc -Descending)) {
                    try { Assert-DfmExecutable $backup.FullName }
                    catch { continue }
                    Move-Item -LiteralPath $backup.FullName -Destination $exe
                    break
                }
            }
            if ($downloadError) { throw $downloadError }
            $update = Test-Path -LiteralPath $exe -PathType Leaf
            if ($update) {
                # Shipped launchers recover only .old-<PID>.exe. The swap mutex also protects a collision retry.
                $old = "$exe.old-$PID.exe"
                if (Test-Path -LiteralPath $old) {
                    $n = 2147483644
                    do {
                        $old = "$exe.old-$n.exe"
                        $used = (Test-Path -LiteralPath $old) -or (Get-Process -Id $n -ErrorAction SilentlyContinue)
                        $n -= 4
                    } while ($used)
                }
                Move-Item -LiteralPath $exe -Destination $old
            }
            $installed = $false
            try {
                Move-Item -LiteralPath $new -Destination $exe
                $installed = $true
                # Release the swap lock before launching so the new app can run startup cleanup unblocked,
                # while keeping the installer lock held across startup verification and rollback.
                $gate.ReleaseMutex()
                $locked = $false
                # The verified Windows GUI image opens visibly without inheriting the caller's pipes.
                $app = New-Object -TypeName Diagnostics.Process
                try {
                    $app.StartInfo.FileName = $exe
                    $app.StartInfo.WorkingDirectory = $dir
                    $app.StartInfo.UseShellExecute = $true
                    if (-not $app.Start()) { throw 'Dio File Manager did not start.' }
                    if ($app.WaitForExit(300) -and $app.ExitCode -ne 0) {
                        throw "Dio File Manager exited during startup (exit code $($app.ExitCode))."
                    }
                } finally { $app.Dispose() }
            } catch {
                try {
                    if (-not $locked) {
                        try { $locked = $gate.WaitOne(12000) }
                        catch [Threading.AbandonedMutexException] { $locked = $true }
                        if (-not $locked) { throw 'Could not re-acquire the update lock for rollback.' }
                    }
                    $ownsInstalled = $installed -and (Test-Path -LiteralPath $exe -PathType Leaf) -and
                        ((Get-DfmHash $exe) -eq $newHash)
                    if ($ownsInstalled -and (-not $update -or (Test-Path -LiteralPath $old -PathType Leaf))) {
                        Move-Item -LiteralPath $exe -Destination $new
                        if ($update) { Move-Item -LiteralPath $old -Destination $exe }
                    } elseif ($update -and -not (Test-Path -LiteralPath $exe -PathType Leaf) -and (Test-Path -LiteralPath $old -PathType Leaf)) {
                        Move-Item -LiteralPath $old -Destination $exe
                    }
                } catch { throw "Could not roll back Dio File Manager. Check $dir for the previous executable. $_" }
                throw
            }
            if (-not $locked) {
                try { $locked = $gate.WaitOne(12000) }
                catch [Threading.AbandonedMutexException] { $locked = $true }
            }
            if ($locked) {
                Get-DfmBackups | ForEach-Object {
                    Remove-Item -LiteralPath $_.FullName -Force -ErrorAction SilentlyContinue
                }
            }
        } finally {
            if ($locked) { $gate.ReleaseMutex() }
            $gate.Dispose()
            if ($installLocked) { $installGate.ReleaseMutex() }
            $installGate.Dispose()
        }
    } finally {
        Remove-Item -LiteralPath $new -Force -ErrorAction SilentlyContinue
        if ($sums) { Remove-Item -LiteralPath $sums -Force -ErrorAction SilentlyContinue }
    }

    $lnk = Join-Path ([Environment]::GetFolderPath('Programs')) 'Dio File Manager.lnk'
    $shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut($lnk)
    $shortcut.TargetPath = $exe
    $shortcut.WorkingDirectory = $dir
    $shortcut.IconLocation = "$exe,0"
    $shortcut.Save()

    if ($useDefault) {
        $p = Start-Process -FilePath $exe -WorkingDirectory $dir -ArgumentList '--default-fm', 'on' -PassThru -WindowStyle Hidden
        $p.WaitForExit()
        if ($p.ExitCode -ne 0) { throw "Dio File Manager is installed in $dir, but the Default File Manager setup failed (exit code $($p.ExitCode))." }
    }

    Write-Host "Dio File Manager is installed in $dir."
    $hint = 'Main Menu (' + [char]0x2261 + ') > Use as Default File Manager.'
    if ($useDefault) { $hint += ' Sign out and back in for Win+E.' }
    Write-Host $hint
} @args

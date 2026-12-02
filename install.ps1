# Installs and opens Dio File Manager for the current Windows user. Run it again to update.
#   irm https://github.com/omid3098/dio-file-manager/releases/latest/download/install.ps1 | iex
# Use -Default when running the script directly, or set DFM_INSTALL_DEFAULT=1 before the line above to opt in.
# To give folders and Win+E back to Explorer:
#   & "$env:LOCALAPPDATA\Programs\Dio File Manager\dio-file-manager.exe" --default-fm off

& {
    param([switch]$Default)

    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'   # the progress bar slows the download in Windows PowerShell 5.1
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

    $url = 'https://github.com/omid3098/dio-file-manager/releases/latest/download/dio-file-manager.exe'
    $dir = Join-Path $env:LOCALAPPDATA 'Programs\Dio File Manager'
    $exe = [IO.Path]::GetFullPath((Join-Path $dir 'dio-file-manager.exe'))
    $id = [Guid]::NewGuid().ToString('N')
    $new = "$exe.download-$id"
    $old = "$exe.old-$PID.exe"
    $useDefault = $Default -or $env:DFM_INSTALL_DEFAULT -eq '1'

    New-Item -ItemType Directory -Force $dir | Out-Null
    Write-Host 'Downloading Dio File Manager...'
    try {
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $new
        $pe = [IO.BinaryReader]::new([IO.File]::OpenRead($new))
        try {
            $invalid = 'The downloaded file is not a Windows executable for x64.'
            $size = $pe.BaseStream.Length
            if ($size -lt 256 -or $pe.ReadUInt16() -ne 0x5a4d) { throw $invalid }
            $pe.BaseStream.Position = 60
            $offset = $pe.ReadUInt32()
            if ($offset -lt 64 -or $offset -gt ($size - 96)) { throw $invalid }
            $pe.BaseStream.Position = $offset
            if ($pe.ReadUInt32() -ne 0x4550 -or $pe.ReadUInt16() -ne 0x8664) { throw $invalid }
            $pe.BaseStream.Position = $offset + 20
            $optional = $pe.ReadUInt16()
            $flags = $pe.ReadUInt16()
            if ($optional -lt 70 -or $optional -gt ($size - $offset - 24) -or
                ($flags -band 0x2002) -ne 2 -or $pe.ReadUInt16() -ne 0x20b) { throw $invalid }
            $pe.BaseStream.Position = $offset + 92
            if ($pe.ReadUInt16() -ne 2) { throw $invalid }
        } finally { $pe.Dispose() }

        # Match update.c's gate_name and recover, including the backup owner's PID.
        $hash = [bigint]::Parse('14695981039346656037')
        $mask = [bigint][uint64]::MaxValue
        foreach ($ch in $exe.Replace('/', '\').ToCharArray()) {
            $hash = (($hash -bxor [int][char]::ToLowerInvariant($ch)) * 1099511628211L) -band $mask
        }
        $gate = [Threading.Mutex]::new($false, ('Local\DioFmUpdate_{0:x16}' -f [uint64]$hash))
        $locked = $false
        try {
            try { $locked = $gate.WaitOne(12000) }
            catch [Threading.AbandonedMutexException] { $locked = $true }
            if (-not $locked) { throw 'Another window is updating Dio File Manager. Try again.' }

            $update = Test-Path -LiteralPath $exe -PathType Leaf
            if ($update) { Move-Item -LiteralPath $exe -Destination $old }
            $installed = $false
            try {
                Move-Item -LiteralPath $new -Destination $exe
                $installed = $true
                # The verified Windows GUI image opens visibly without inheriting the caller's pipes.
                $app = New-Object -TypeName Diagnostics.Process
                try {
                    $app.StartInfo.FileName = $exe
                    $app.StartInfo.WorkingDirectory = $dir
                    $app.StartInfo.UseShellExecute = $true
                    if (-not $app.Start()) { throw 'Dio File Manager did not start.' }
                } finally { $app.Dispose() }
            } catch {
                try {
                    if ($installed) { Move-Item -LiteralPath $exe -Destination $new }
                    if ($update) { Move-Item -LiteralPath $old -Destination $exe }
                } catch { throw "Could not roll back Dio File Manager. Check $dir for the previous executable. $_" }
                throw
            }
            Get-ChildItem -LiteralPath $dir -Filter 'dio-file-manager*.old*.exe' -File -ErrorAction SilentlyContinue |
                Remove-Item -Force -ErrorAction SilentlyContinue
        } finally {
            if ($locked) { $gate.ReleaseMutex() }
            $gate.Dispose()
        }
    } finally {
        Remove-Item -LiteralPath $new -Force -ErrorAction SilentlyContinue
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

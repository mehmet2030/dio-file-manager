# Installs and opens Dio File Manager for the current Windows user. Run it again to update.
#   irm https://github.com/omid3098/dio-file-manager/releases/latest/download/install.ps1 | iex
# Use -Default when running the script directly, or set DFM_INSTALL_DEFAULT=1 before the line above to opt in.
# To give folders and Win+E back to Explorer:
#   & "$env:LOCALAPPDATA\Programs\Dio File Manager\dio-file-manager.exe" --default-fm off

param([switch]$Default)

& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'   # the progress bar slows the download in Windows PowerShell 5.1
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

    $url = 'https://github.com/omid3098/dio-file-manager/releases/latest/download/dio-file-manager.exe'
    $dir = Join-Path $env:LOCALAPPDATA 'Programs\Dio File Manager'
    $exe = Join-Path $dir 'dio-file-manager.exe'
    $id = [Guid]::NewGuid().ToString('N')
    $new = "$exe.download-$id"
    $old = "$exe.old-$id.exe"
    $update = Test-Path -LiteralPath $exe -PathType Leaf

    New-Item -ItemType Directory -Force $dir | Out-Null
    Write-Host 'Downloading Dio File Manager...'
    try {
        Invoke-WebRequest -UseBasicParsing -Uri $url -OutFile $new
        $download = [IO.File]::OpenRead($new)
        try {
            if ($download.Length -lt 64 -or $download.ReadByte() -ne 77 -or $download.ReadByte() -ne 90) {
                throw 'The downloaded file is not a Windows executable.'
            }
        } finally { $download.Dispose() }

        # A running copy can be renamed, and stays available for rollback until the new copy is in place.
        if ($update) { Move-Item -LiteralPath $exe -Destination $old }
        try { Move-Item -LiteralPath $new -Destination $exe }
        catch {
            if ($update) {
                try { Move-Item -LiteralPath $old -Destination $exe }
                catch { throw "Could not install or restore Dio File Manager. The previous executable is at $old. $_" }
            }
            throw
        }
        if ($update) { Remove-Item -LiteralPath $old -Force -ErrorAction SilentlyContinue }
    } finally {
        Remove-Item -LiteralPath $new -Force -ErrorAction SilentlyContinue
    }

    $lnk = Join-Path ([Environment]::GetFolderPath('Programs')) 'Dio File Manager.lnk'
    $shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut($lnk)
    $shortcut.TargetPath = $exe
    $shortcut.WorkingDirectory = $dir
    $shortcut.IconLocation = "$exe,0"
    $shortcut.Save()

    $useDefault = $Default -or $env:DFM_INSTALL_DEFAULT -eq '1'
    if ($update -and -not $useDefault) {
        $p = Start-Process -FilePath $exe -ArgumentList '--default-fm', 'status' -PassThru -WindowStyle Hidden
        $p.WaitForExit()
        $useDefault = $p.ExitCode -eq 0
    }
    if ($useDefault) {
        # Wait only for this process. The Win+E helper can stay running.
        $p = Start-Process -FilePath $exe -ArgumentList '--default-fm', 'on' -PassThru -WindowStyle Hidden
        $p.WaitForExit()
        if ($p.ExitCode -ne 0) { throw "Dio File Manager is installed in $dir, but the Default File Manager setup failed (exit code $($p.ExitCode))." }
    }

    Start-Process -FilePath $exe -NoNewWindow
    Write-Host "Dio File Manager is installed in $dir."
}

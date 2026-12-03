One file for Windows 11, written in C.

Install or update Dio File Manager from PowerShell. The script adds it to the Start menu and opens it. Updates keep your current default file manager setting.

Download `install.ps1` from this release and run the local copy in PowerShell. It verifies the downloaded executable against `SHA256SUMS.txt` before installing it, and it never runs itself from the internet.

```powershell
.\install.ps1
```

Or download `dio-file-manager.exe` below, put it in a folder of your own and run it. The file is not signed, so Windows may warn you the first time.

To make Dio your default file manager, choose **Use as Default File Manager** from the main menu (≡). Sign out and back in for Win+E. To turn it off, clear the same option or run this in PowerShell.

```powershell
& "$env:LOCALAPPDATA\Programs\Dio File Manager\dio-file-manager.exe" --default-fm off
```

If Win+E still fails after an interrupted setup, turn off Default File Manager, run the command below and sign out and back in. If Dio still holds Win+E, sign out and back in before retrying. For a manual installation, use the path to your own copy in both commands.

```powershell
& "$env:LOCALAPPDATA\Programs\Dio File Manager\dio-file-manager.exe" --default-fm reset-wine
```

To uninstall, turn off Default File Manager (if turning it off reports an error, run the `--default-fm off` command above) and close Dio. If you manually replaced the executable just before turning off the default, sign out and back in before deleting it so cleanup can run. Delete `%LOCALAPPDATA%\Programs\Dio File Manager` and the **Dio File Manager** shortcut in Start menu Programs (`shell:Programs`). If you downloaded the executable by hand, remove it from the folder you chose. If Dio was the default this session, sign out and back in before removing any remaining `%LOCALAPPDATA%\dio-file-manager` folder. Delete `%APPDATA%\dio-file-manager` to remove saved settings and history.

See the [Code signing policy](https://github.com/mehmet2030/dio-file-manager#code-signing-policy) for signing status, approvers and privacy details.

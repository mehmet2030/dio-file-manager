One file for Windows 11, written in C.

Install or update Dio File Manager from PowerShell. The script adds it to the Start menu and opens it. Updates keep your current default file manager setting.

```powershell
irm https://github.com/omid3098/dio-file-manager/releases/latest/download/install.ps1 | iex
```

Or download `dio-file-manager.exe` below, put it in a folder of your own and run it. The file is not signed, so Windows may warn you the first time.

To make Dio your default file manager, choose **Use as Default File Manager** from the main menu (≡). To turn it off, clear that option or run `dio-file-manager.exe --default-fm off` from the install folder.

If Win+E still fails after interrupted setup, turn off Default File Manager, run `dio-file-manager.exe --default-fm reset-wine`, and sign out and back in. If the helper still holds Win+E, sign out and back in before retrying the command.

To uninstall, turn off Default File Manager and close Dio. Delete the installed folder `%LOCALAPPDATA%\Programs\Dio File Manager` and its Start menu shortcut, or delete the executable if you downloaded it by hand.

# Tabora

Tabora combines windows from different applications into a single tabbed group. You can keep your browser, a text document, and File Explorer together and switch between them using a shared tab bar.

## Download for Windows x64

Open **Releases** and choose one of the two files under **Assets**.

| File | How to get started |
| --- | --- |
| `Tabora-Setup-x64.exe` | Run the setup wizard. You can choose the installation folder, create a desktop shortcut, and enable automatic startup. Administrator privileges are not required. |
| `Tabora-Portable-x64.zip` | Extract the archive to a folder with write permissions and run `Tabora.exe`. Your selected theme is stored in `theme.json` alongside the application. |

Tested on Windows 10 22H2 x64. Windows 11 has not been tested yet. Neither the application nor the installer is digitally signed. To verify your download, compare its SHA-256 checksum with `SHA256SUMS.txt` provided in the same release.

## How to work with windows

1. Launch Tabora. Its icon will appear in the system tray.
2. Drag a window by its title bar onto another window's title bar. Hold it there for about half a second and release when the hint appears.
3. Click a tab to switch between windows. To move the entire group, drag an empty area of the tab bar.
4. To detach a window, drag its tab outside the tab bar.
5. Click **×** on the right side of the tab bar. **No, ungroup** keeps the windows open individually. **Yes, close** asks the applications to close their windows. Press **Esc** to cancel.

To change the theme, right-click the tab bar or the Tabora system tray icon. System, light, and dark themes are available.

## Updating and uninstalling

Select **Exit Tabora** from the system tray menu. Grouped windows will remain open individually. Then run the new installer or replace the extracted portable executable, keeping your `theme.json` file.

The installed version can be uninstalled through Windows app settings. To remove the portable version, simply exit Tabora and delete its files.

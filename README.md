# obs-audio-recorder

[**下載 Windows x64 一鍵安裝檔**](https://github.com/sapertf/obs-audio-recorder/releases/latest/download/obs-audio-recorder-setup.exe) · [版本、手動安裝包與 SHA-256 校驗碼](https://github.com/sapertf/obs-audio-recorder/releases/latest)

在 OBS Studio 裡按一下「開始錄音」，直接把處理過的麥克風、遊戲聲和混音存成一個多軌檔、合併混音，或每軌各一檔。支援 MKA、純音訊 MP4、MP3、WAV 和 FLAC。無須錄影或事後轉檔。

An independent Windows x64 plugin for OBS Studio 31.1–33.x. Record up to six stereo tracks in a single MKA or audio-only MP4, multichannel WAV/FLAC, separate files or a stereo mix with shared source filters and optional recording-only volume and routing. Traditional Chinese UI. Run the installer again after upgrading OBS to switch codec libraries or plugin locations.

![OBS 控制區的開始錄音按鈕](buttons.png)

## 哪些版本能用？

**v6.2.0** 的同一個離線安裝檔適用於 Windows x64。安裝程式會檢查 OBS 主程式版本、核心架構及編碼庫，自動選擇對應外掛。只需要你平常使用的那一版 OBS。

| OBS 穩定版範例 | OBS 隨附的編碼庫 | 外掛目錄 |
| --- | --- | --- |
| 31.1.2、32.0.4、32.1.2 | FFmpeg 7（61 / 59） | 傳統 |
| 32.2.2 | FFmpeg 8（62 / 60） | 傳統 |
| 33.0.3、33.1.0 | FFmpeg 8（62 / 60） | [新版](https://obsproject.com/kb/legacy-plugin-developer-info) |

v6.2.0 以 31.1.2、32.2.2 和 33.1.0 可攜副本測試。其餘表列版本曾以 v6.1.0 測試。其他 31.1.x、32.x 和 33.x 版本通過上述檢查即可安裝，未逐版驗證。OBS 34 以上、未知編碼庫、ARM64 原生版均不在本版支援範圍。建議先錄一小段，分別播放各軌再正式錄音。

**更新 OBS 後請重跑安裝檔**，特別是跨到 32.2 或 33 時。已裝的 DLL 不會自行切換。若仍使用 31.1.2 和 v6.0.0，可繼續使用，[舊版下載](https://github.com/sapertf/obs-audio-recorder/releases/tag/v6.0.0)仍保留。

## 安裝與第一次錄音

1. 確認版本在上方範圍內。請先結束錄影、直播及重播緩衝，再關閉 OBS。
2. 執行上方的 `obs-audio-recorder-setup.exe`。安裝檔未簽章，請從本專案下載，可用 PowerShell 的 `Get-FileHash .\obs-audio-recorder-setup.exe` 比對版本頁的校驗碼。
3. 重開 OBS，按「開始錄製」下方「開始錄音」旁的齒輪，選擇格式和儲存位置。預設在「音樂」底下的 `OBS Audio`。也可以從「工具 → 純音訊錄製」開啟。
4. 按「開始錄音」，結束時按「停止錄音」。預設每軌各有一個立體聲檔，檔名以同一時間開頭，結尾為 `_T1`、`_T2` 等。可在「設定 → 快速鍵」搜尋「純音訊錄製」。

安裝程式離線運作。MP3、FLAC 和 AAC 使用 OBS 隨附的 FFmpeg 編碼器，WAV 直接寫入，無須安裝 Audacity、額外編碼器或 Python。

## 一個檔案裡保留多條音軌

在齒輪內將「儲存方式」切換成 **單檔多軌**，選擇 **MKA / MP3 · 192 kbps**。例如錄第 1、2、3 軌時，只會得到一個結尾為 `_T1_T2_T3.mka` 的檔案，包含三條獨立立體聲音軌。播放器通常會先播放第一條，可從音軌選單切換。上傳服務可能只讀第一條，請先試傳短檔。

| 儲存方式 | 輸出 | 適用情境 |
| --- | --- | --- |
| 每軌一檔（預設） | 每條軌各一個立體聲檔 | 相容舊版，分別交付或上傳 |
| 單檔多軌 | 一個檔案，保留各軌 | 多軌備份或交給後製 |
| 合併混音 | 一個立體聲檔，等比例平均所選音軌 | 分享試聽，不能再分離 |

若第 1 軌已是完整混音，只要上傳成品可直接選第 1 軌。把完整混音再與其分軌合併，可能改變音量比例。

### 單檔多軌格式

| 格式 | 最多立體聲軌 | 檔案內的配置 |
| --- | --- | --- |
| MKA / MP3 | 6 | 獨立 MP3 音軌，標示原始 OBS 軌號 |
| MP4 / AAC | 6 | 獨立 AAC 音軌，沒有影像 |
| MKA / FLAC | 6 | 獨立無損音軌 |
| WAV | 6 | 最多 12 聲道，依軌號由小至大，每軌左、右各一聲道 |
| FLAC | 4 | 最多 8 聲道，依軌號配對。超過 4 軌自動改用 MKA / FLAC |

一般 `.mp3` 沒有多條獨立立體聲音軌的容器結構，選單檔多軌時會改用相同位元率的 MKA / MP3。WAV 和 FLAC 的聲道會由播放軟體解讀，部分軟體可能當作環繞音效播放。若希望能直接切換音軌，選 MKA 或 MP4。務必正常停止錄音，特別是 MP4 需要在結束時寫入索引。

### 錄三軌一小時的上傳容量

MKA 只負責封裝，音訊只編碼一次。位元率為**每條立體聲音軌**的設定，容量約為各軌相加，另有少量封裝開銷。FLAC 使用無損壓縮，WAV 使用未壓縮 PCM。

| 設定 | 三軌合計 | 只錄單一混音 |
| --- | ---: | ---: |
| MP3 128 kbps | 173 MB | 58 MB |
| MP3 192 kbps | 259 MB | 86 MB |
| MP3 320 kbps | 432 MB | 144 MB |
| WAV 24 位元，48 kHz | 3,110 MB | 1,037 MB |

MP4 的 AAC 採目標位元率，實際大小依內容而定。

## 如何把人聲和桌面聲音分開

取消「跟隨 OBS 錄影選軌」，按快速選擇軌數 **3**，勾選「使用獨立混音」，再開啟「錄音專用進階設定」。例如可以這樣勾選。

| 來源 | 第 1 軌，完整混音 | 第 2 軌，人聲 | 第 3 軌，桌面 |
| --- | --- | --- | --- |
| 麥克風 | ✓ | ✓ | |
| 桌面音效 | ✓ | | ✓ |

按「套用至錄音」。剪輯時若已使用第 2、3 軌，請將第 1 軌靜音，避免疊加。錄音可選 1 至 6 軌，也可單獨勾第 2、4 軌。增加軌數後，記得為新軌道分配來源。

![錄音專用混音，合成音源示例](advanced.png)

- **跟隨 OBS 錄影選軌**會鎖住軌數、選軌框和複製按鈕。取消後恢復之前手動選擇的軌號。「複製錄影音軌設定」只複製軌號一次。
- **使用獨立混音**時，錄音音量、分軌、額外單聲道、左右平衡和同步位移各自儲存，不改動 OBS 錄影或監聽。若要更新起點，可在進階設定重新複製 OBS 來源設定。每個來源送往各軌的音量相同。
- **共用來源濾鏡和靜音**。OBS 的限制器、壓縮器、噪音閘、等化器等會影響錄音。OBS 已合併或移除的聲道無法還原。錄音端若再加大音量，仍可能超過限制器的上限。
- 獨立混音在開始錄音時讀取啟用中的來源。切換場景而要加入新來源時，請停止後重錄。取消「使用獨立混音」可直接錄 OBS 混好的音軌，原獨立設定會保留。

## 格式與容量

| 格式 | 音質 | 每軌每小時約佔空間 |
| --- | --- | --- |
| MP3、MKA / MP3、MP4 / AAC | 96、128、160、192、256、320 kbps | 43.2、57.6、72、86.4、115.2、144 MB |
| WAV | 16、24 位元 PCM | 48 kHz 立體聲約 691.2、1036.8 MB |
| FLAC、MKA / FLAC | 16、24 位元無損壓縮 | 依內容而定 |

取樣率跟隨 OBS，建議使用 44.1 或 48 kHz。錄人聲可先試 MP3 128 kbps，三軌一小時合計約 173 MB。剪輯可用 FLAC 或 WAV。WAV 超過 4 GiB 時使用 RF64 大型音訊檔格式。

## 自訂安裝、升級與移除

預設檢查 `%ProgramFiles%\obs-studio`。自訂安裝位置可在 PowerShell 執行以下其中一行。可攜版根目錄須有 `portable_mode.txt`。

```powershell
.\obs-audio-recorder-setup.exe --obs "D:\obs-studio"
.\obs-audio-recorder-setup.exe --portable "D:\OBS-portable"
```

- 一般安裝需要寫入 `%ProgramData%\obs-studio\plugins` 的權限。手動安裝時，從 ZIP 選擇與上表相符的 **一個** 子目錄（`legacy-ff7`、`legacy-ff8` 或 `modern-ff8`），將其中的 `audio-take` 資料夾複製到該位置。
- 可攜版手動安裝時，OBS 31、32 只複製對應的 `audio-take.dll` 至 `obs-plugins\64bit`。OBS 33 將 `modern-ff8` 下的 `audio-take` 整個複製至 `plugins`。
- 為了沿用舊版設定，內部檔名保留 `audio-take.dll`。同一路徑更新不同版本前會在 DLL 旁留下 `.bak`。相同版本重複執行不另建備份。需要還原時，關閉 OBS，將相容備份複製回原 DLL 檔名。跨到 33 時安裝至新目錄，舊路徑檔案保留，OBS 優先載入新目錄。
- 移除時先關閉 OBS。一般版移除 `%ProgramData%\obs-studio\plugins\audio-take`，可攜版移除上述 DLL。設定保留在 OBS 設定目錄的 `plugin_config\audio-take`，錄音檔另存於自選資料夾。

## 開發與測試

使用 Visual Studio 2022 C++ x64 建置工具、Windows SDK、7-Zip、curl 和 tar。在 x64 開發人員 PowerShell 執行以下指令。準備腳本會下載並核對 Qt 6.8.3 和 FFmpeg 7.1、8.1 的開發檔。

```powershell
.\prepare.ps1
.\build.cmd
```

產物為 `build\audio-take.dll`（FFmpeg 7）、`build\audio-take-ff8.dll`（FFmpeg 8）與 `build\obs-audio-recorder-setup.exe`。兩份 DLL 擇一安裝，目標檔名都為 `audio-take.dll`。發行版使用編譯最佳化，省略偵錯符號。

整合測試需要 Python 3.12、NumPy、soundfile 0.13.1 及 PyAV 16.1.0。從 [OBS 官方版本頁](https://github.com/obsproject/obs-studio/releases) 選一個 Windows x64 ZIP，解壓至 `lab\obs-版本號`（31.1.2 使用 `lab\portable`），使副本根目錄下有 `bin\64bit\obs64.exe`。**只用可丟棄的實體副本**，測試會改寫副本設定、停用部分模組並關閉該副本。勿將測試用的 `zz-audio-test.dll` 安裝到日常使用的 OBS。下例使用 33.1.0。

```powershell
.\build.cmd test
python .\test_obs.py --obs 33.1.0
python .\test_obs.py --obs 33.1.0 --44100
```

測試以兩個合成音源和增益濾鏡檢查安裝、選軌、輸出檔解碼、音量、同步及原 OBS 混音。單檔測試會檢查各音軌的名稱、內容、聲道與同步，另測試從第 2 軌開始的選軌和雙軌合併。未涵蓋所有第三方濾鏡或剪輯軟體。

## 授權

本專案採用 [GNU GPL 第 3 版或更新版本](LICENSE)（GPL-3.0-or-later）。這是獨立開發的社群外掛，與 OBS Project 無隸屬關係。程式、測試與文件由 Codex 協助製作。

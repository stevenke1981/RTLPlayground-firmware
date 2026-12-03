# Sirivision SR-S25G2206F-N 刷入 RTLPlayground（繁體中文說明）

> 適用：機身標籤為 **SR-S25G2206F-N** 的 4×2.5G + 2×SFP+ 交換器（RTL8372N，PCB `SR-S25G2206F-N-V1.2`）。
> 原廠韌體是網頁管理型的「Web-Smart Switch」（系統資訊顯示：4x2.5G+2x10G SFP、HW V1.1、FW V3.0.2）。
> 硬體細節見 [devices/SR-S25G2206F-N-V1.2.md](devices/SR-S25G2206F-N-V1.2.md)。

**原廠網頁分辨不出 SR-S25G2206F-N 與 S25G2206FP**，兩者顯示的型號字串、硬體版本都一樣，但 SFP、重置、LED 腳位不同。**一定要看機身標籤**再選映像：

| 機身標籤 | 建置用的 MACHINE |
|---|---|
| SR-S25G2206F-N | `SIRIVISION_SR_S25G2206F` |
| S25G2206FP | `SIRIVISION_S25G2206FP_V1_1` |

## 這個分支的改動（`build/sirivision-s25g2206fp`）

| Commit | 內容 |
|---|---|
| a9b94c6、6f24e3e、b8c1950 | GitHub Actions：以 matrix 同時建置上表兩種機型，產生一般映像與 OEM 升級映像，附 `SHA256SUMS`。映像檔名包含 commit hash。 |
| 1e931a0 | 網頁預設密碼改為 `admin`（`cmd_parser.c` 的 `PASSWORD`、`tools/httpd_sim.py`、README）。 |
| 21ee9b2、549e6cc | 內嵌預設設定 `configs/SIRIVISION_SR_S25G2206F.txt`：備援 IP 192.168.1.199、閘道 192.168.1.254、`ip dhcp`。**不含 MAC**，每台用晶片產生的 MAC，不會互相衝突。 |
| 1875967 | 新增繁體中文（台灣用語）網頁介面 `LANG.tw`，共 386 個字串。瀏覽器語言為 zh-TW、zh-HK、zh-MO、zh-Hant* 時自動選用。 |
| 5957472 | 網頁設定編輯器認得 `mac xx:xx:xx:xx:xx:xx` 指令（僅限單播位址）；存檔時新的 `mac` 行會取代舊的。 |
| 197bbd9 | SFP 資訊新增「波長（TX）」，讀自模組 EEPROM（A0h 60–61）。`ports.json` 新增 `sfp_wl`、`sfp_tech`。使用 BiDi 單芯模組時，可用來確認兩端的發射波長是否互補。 |
| 8bb1020 | 依模組 EEPROM 內的門檻（A2h 0–39），把溫度、電壓、偏壓、TX／RX 功率各自標示為「正常／警告／警報」，並列出正常範圍；另新增「接頭」（SC/LC/DAC…）與「傳輸距離」（A0h 2、14–19）。 |
| 005ad69 | 「系統」頁的啟動設定新增「下載備份」（下載 Flash 中的設定，檔名 `<主機名稱>-config-YYYYMMDD.txt`，**內含明文密碼**）與「從檔案載入」（只載入編輯器，仍須按「寫入 Flash」）。 |
| babd60a | 每 5 秒讀取 SFP 模組自帶的告警／警告旗標（SFF-8472 A2h 112–117），有變化就輸出一行 `<SFP-DDM>  port: 6  alarm: RX-LO  warning: …`，同時送到 syslog。網頁頂端埠列中，有連線的 SFP 埠超出門檻時會顯示黃色（警告）或紅色（警報）「!」。 |

映像從 Actions 的 artifact `rtlplayground-SIRIVISION_SR_S25G2206F` 下載：

| 檔案 | 用途 |
|---|---|
| `rtlplayground_oem_upgrade-SIRIVISION_SR_S25G2206F.bin`（約 528 KB） | **第一次**從原廠韌體刷入，在原廠 loader 頁上傳 |
| `rtlplayground-v0.1.0-<hash>-SIRIVISION_SR_S25G2206F.bin`（512 KB） | 已經是 RTLPlayground 時，從其網頁「韌體」頁升級（啟動設定會保留） |

刷完後的預設值：
- 密碼 `admin`（只有密碼，沒有帳號）。
- 有 DHCP 就自動取得 IP；沒有 DHCP 則用 192.168.1.199。
- 介面語言依瀏覽器自動選擇。
- MAC 依晶片產生，開頭為 `06:`。

## 從原廠韌體刷入

1. **看機身標籤**，確認是 `SR-S25G2206F-N`。
2. 電腦設定 192.168.1.x 的固定 IP（例如 192.168.1.200/24），開啟原廠網頁 http://192.168.1.199。
   - 記下「MAC 地址」。
   - 到「工具 → 备份配置」下載原廠設定備份。**這個檔案內含明文密碼，請勿公開。**
3. 進入 loader：「工具 → 固件更新 → 进入加载模式」。
   - 交換器重新啟動後，標題變成「Realtek Web-Smart Switch」，表示已進入 loader。
   - 等同於 `POST /fwug.cgi`，內容為 `cmd=enter_loader`。
4. 點「HTTP Firmware Upgrade」，選擇 OEM 升級映像，按 Upgrade。
   - 送出的表單：`POST /httpupg.cgi?cmd=fw_upgrade`，欄位名稱 `file`。
   - **請用瀏覽器上傳**。用 PowerShell `Invoke-WebRequest` 上傳時，loader 會中斷連線。
5. **等約 5 分鐘後，斷電 10 秒再插回。**
   - 兩台實測都一樣：寫入後網路孔一直沒有 link，斷電重開後才出現 RTLPlayground 登入頁。
   - 寫入期間（上傳後前 5 分鐘）請勿斷電。
6. 開啟 http://192.168.1.199，用密碼 `admin` 登入。
   - 想沿用原廠 MAC：到「系統」頁的設定編輯器，加上一行 `mac xx:xx:xx:xx:xx:xx`（填步驟 2 記下的值），其他行保留，寫入 Flash 後重新啟動。
   - 多台同時接在**沒有 DHCP** 的同一個網段時，每台要設不同的固定 IP。
   - 建議改用較強的密碼：加一行 `passwd <新密碼>`。

## 救援

- **忘記密碼**：每次開機會先套用內建密碼 `admin`，啟動設定若有 `passwd` 行才會覆蓋。沒設過 `passwd` 時，重新啟動後就能用 `admin` 登入。
- **備份與還原設定**：在「系統」頁按「下載備份」存成文字檔；還原時按「從檔案載入」，檢查內容後按「寫入 Flash」。
- **恢復預設設定**：在「系統」頁的指令欄執行 `factory-reset`，會寫回內嵌的預設設定並重新啟動。
  - 韌體也支援重置鍵長按 10 秒以上，但上游文件記載這塊板子只留了重置鍵焊點，出貨時沒有裝按鍵。
- **完全無法開機**：用 SOIC-8 夾子加 CH341A，把 512 KB 一般映像直接寫入 flash 晶片。寫入前先備份整顆 flash。

## 實測紀錄（2026-12-03）

- **第一台**：
  - 第一次從原廠刷入時，誤用了 `SIRIVISION_S25G2206FP_V1_1` 的 OEM 映像（v0.1.0-b8c1950）。韌體能開機、網頁可登入，但 LED 不亮。
  - 改從 RTLPlayground 網頁上傳正確機型的一般映像（網頁會警告機型不同），就完全恢復了。所以刷錯成這兩種機型之一，可以從網頁救回。
  - 之後依序從網頁升級到 1875967、5957472。
- **第二台**：直接用 5957472 的 OEM 升級映像，照上述流程一次完成。

確認項目：
- 網頁顯示 hw「Sirivision SR-S25G2206F」、PCB `SR_S25G2206F_N_V1_2`。
- LED 正常。
- 2.5G RJ45 連線正常。
- SFP 模組資訊與 DDM 讀值正常（溫度、電壓、偏壓電流、TX 功率）。
- 設定 `mac` 行後，原廠 MAC 生效。
- RSTP 啟用後連接埠正常轉送。
- 繁中介面顯示正常。

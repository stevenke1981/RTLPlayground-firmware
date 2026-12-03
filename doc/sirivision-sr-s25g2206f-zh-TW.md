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
| 5cbafdc | 網頁：系統頁的設定編輯器可「與 Flash 比對」，列出差異行；SFP 連接埠詳細資料顯示 DDM 趨勢圖（溫度、TX／RX 功率，最近約 5 分鐘，只存在頁面記憶體中）。 |
| 2ec78cb、c1f52fb | 靜態 MAC 項目（`l2 static`）、MAC 老化時間（`l2 age`）、迴路偵測（`loopdet`）。MAC 位址表頁可新增靜態項目與設定老化時間；生成樹頁有迴路偵測卡片。 |
| e60a9a6、e1027ea | QoS（`qos`）、連接埠安全（`psec`）、唯讀 SNMP v1/v2c（`snmp`）。網頁新增 QoS 頁籤、連接埠安全卡片與 SNMP 設定。三者預設皆關閉。 |
| 1b51085、488974e、629be00、dbf1ec0 | 韌體最佳化：移除未使用的 uIP 程式碼，`rtl837x_port.c` 移到 BANK4，數字輸出不再做除法。 |
| d756237 | **右側 SFP（SerDes 0）的 1G／2.5G 模組修正**：RTL8372N 的初始化只對 SerDes 1 反轉 8B/10B 接收極性，右槽插 1000BASE-X／2500BASE-X 模組時，雖然顯示連線，但每個封包都是 CRC 錯誤（10G 模組與 DAC 不受影響）。現在 SerDes 0 接 SFP 時也會反轉。實測：2.5G BiDi 單芯模組在右槽雙向零錯誤。 |
| 7db712a、47f47bc、cc178d9、4495c78、c6c68d0 | 堆疊空間修正：恢復 uIP 統計（`UIP_CONF_STATISTICS 1`），新程式避免把參數與布林值放在直接 RAM；堆疊剩餘 140 bytes。 |
| d43f1ef、baae4e2、819dca2、6e95814 | CI：檢查是否直接呼叫到其他 code bank，堆疊少於 140 bytes 即失敗；失敗時仍保留 `.asm` 檔。 |
| 3de183f | 網頁：連接埠安全的提示加入警告，上限可能切斷管理用的連接埠。 |

映像從 Actions 的 artifact `rtlplayground-SIRIVISION_SR_S25G2206F` 下載：

| 檔案 | 用途 |
|---|---|
| `rtlplayground_oem_upgrade-SIRIVISION_SR_S25G2206F.bin`（約 528 KB） | **第一次**從原廠韌體刷入，在原廠 loader 頁上傳 |
| `rtlplayground-v0.1.0-<hash>-SIRIVISION_SR_S25G2206F.bin`（512 KB） | 已經是 RTLPlayground 時，從其網頁「韌體」頁升級（啟動設定會保留） |

刷完後的預設值：
- 密碼 `admin`（只有密碼，沒有帳號）。
- 有 DHCP 就自動取得 IP；沒有 DHCP 則用 192.168.1.199。
  - 已取得 DHCP 位址後，若有連接埠斷線或接上，交換器會向 DHCP 伺服器確認租約；60 秒內沒有回應（例如被移到沒有 DHCP 的網段），就退回 192.168.1.199，並繼續尋找 DHCP 伺服器。伺服器拒絕租約（NAK）或租約到期時也一樣。
  - 主控台 `ip` 會顯示目前位址的來源：`dhcp`、`static, dhcp searching`（退回備援位址、仍在找伺服器）或 `static`。
- 介面語言依瀏覽器自動選擇。
- MAC 依晶片產生，開頭為 `06:`。
- QoS、連接埠安全、迴路偵測與 SNMP 皆預設關閉；SNMP 團體名稱預設為 `public`。

## 新功能用法（尚未在實機驗證）

以下功能**預設皆關閉**，執行指令後才會寫入暫存器或開啟 UDP 埠。未驗證的項目已於各節標註。

### 靜態 MAC 項目與老化時間
網頁：MAC 位址表頁的「靜態項目」卡片與老化時間欄位。
```
l2 static 00:11:22:33:44:55 10 4     新增或取代靜態項目（MAC、VLAN 1-4094、連接埠）
l2 static 00:11:22:33:44:55 10 d     刪除該項目
l2 age 300                           設定老化時間（秒，10-13107）
l2 age                               顯示目前的老化時間
```
- MAC 必須是單播、非全零，且不是交換器自身的位址。連接埠為前面板的實體編號，不可指定 CPU 埠。
- **已實測（部分）**：老化設定確實生效（見「實測紀錄」）。「秒 × 5」的確切倍數仍未量測；靜態項目是否受老化影響也未驗證。

### 迴路偵測
網頁：生成樹頁的「迴路偵測」卡片。
```
loopdet on
loopdet interval 10                  探測間隔，1-60 秒，預設 5
loopdet recover 120                  被阻擋的連接埠幾秒後釋放，0 或 10-3600，預設 60
loopdet clear                        立即釋放所有連接埠
```
- 每個間隔從各個未阻擋的連接埠送出 EtherType `0x9000` 的廣播探測框。探測框回到交換器時，阻擋收到它的連接埠，並記錄 `LOOP: port n blocked, probe from port m`。
- 生成樹啟用時不作用，並會釋放已阻擋的埠。
- **已實測**：單台自迴路的偵測與封鎖（見「實測紀錄」）。
- **未驗證**：跨多台交換器的迴路、多個迴路同時存在。

### QoS
網頁：QoS 頁籤。
```
qos trust 1p                         優先權來源：hw、port、1p、dscp
qos pri 3 5                          連接埠 3 的預設優先權（0-7）
qos 1p 01122334                      802.1p（PCP 0-7）對應優先權，8 位數字
qos dscp 00112233                    DSCP 每 8 個值為一類，第 i 位數字是第 i 類的優先權
qos queue 00112233                   優先權 0-7 對應的佇列，寫入所有連接埠
```
- 未執行 `qos` 指令前不寫入任何暫存器。`qos trust hw` 會還原第一次修改前讀到的值。
- `qos queue` 沒有連接埠參數；8 位數字的第 i 位是優先權 i 的佇列。
- **已實測**：PORT_PRI 與 PORT_PRI_DUP 的讀回、開機預設值（見「實測紀錄」）。
- **未驗證**：實際排程效果（需要流量產生器）。

### 連接埠安全（MAC 位址上限）
網頁：MAC 位址表頁的各連接埠上限與已學習數量。
```
psec 2 8                             連接埠 2 最多學習 8 個位址（1-4096）
psec 2 off                           取消上限
psec                                 顯示動作暫存器與各埠的上限、數量
```
- 設定上限會清除該埠已學習的動態項目，計數重新開始。韌體每秒檢查一次，達到上限時記錄一次 `PSEC: port n reached its limit of m addresses`。
- **不要對管理用的連接埠設定上限。** 到達上限後，該埠新位址的流量可能被丟棄，可能切斷你用來管理交換器的連線。
- **未驗證**：到達上限時的動作（暫存器 0x4f80 的 bits 1:0）。目前只會顯示，沒有指令可以修改，其意義尚未量測。

### SNMP（唯讀 v1／v2c）
網頁：系統頁的 SNMP 設定（開關與團體名稱）。
```
snmp community lab_ro                團體名稱，1-16 字元（A-Z a-z 0-9 _ . -）
snmp on                              開啟 UDP 161
snmp off                             關閉
snmp                                 顯示狀態與團體名稱
```
- **預設團體名稱是 `public`，人人都會試，請先改掉再開啟。** v1／v2c 以明文傳送團體名稱，只在可信任的管理網路中使用。
- 只支援 GET、GETNEXT；GETBULK 以 GETNEXT 回覆；SET 會被拒絕；回覆上限 480 bytes；只能設定一組團體名稱。
- 支援 MIB-II system 群組（1.3.6.1.2.1.1）與實體連接埠的 ifTable 計數器（1.3.6.1.2.1.2.2.1）。
- 程式沒有檢查 VLAN，實際能收到請求的 VLAN 取決於交換器的管理路徑。
- **已實測**：v1／v2c 讀取、2.5G 埠的 ifSpeed、計數器遞增（見「實測紀錄」）。
- **未驗證**：10G 埠的 ifSpeed、多 VLAN 時哪些 VLAN 會收到請求。

### 網頁：設定差異與 SFP DDM 趨勢
- 系統頁的設定編輯器按「與 Flash 比對」，會列出與 Flash 中設定不同的行。
- SFP 連接埠的詳細資料會顯示 DDM 趨勢圖（溫度、TX 功率、RX 功率，最近約 5 分鐘）。資料只存在頁面記憶體中，關閉頁面即消失。

### 實機驗證腳本 `tools/hwcheck.py`
在接到交換器的電腦上執行（只用 Python 標準函式庫）。密碼取自 `RTLP_PASSWORD` 或執行時輸入。每項測試結束都會還原它改過的設定，而且只改執行中的設定、不寫入 Flash。結果會同時寫進目前目錄的 `hwcheck_<日期>_<時間>.log`。

```
python tools/hwcheck.py 192.168.1.199 info            # 版本、新路由、管理用連接埠
python tools/hwcheck.py 192.168.1.199 snmp age qos    # 可全自動完成的項目
python tools/hwcheck.py 192.168.1.199 loop --loop-ports 5,6   # 要手動接一條線形成迴路
python tools/hwcheck.py 192.168.1.199 psec --psec-port 4      # 要接兩台裝置到同一埠
```

- `age`：設 10 秒，ping 一台閒置主機後計時，直到它的 MAC 從表中消失（應為 10–20 秒）。
- `loop`、`psec`：每一步都會先詢問。不可指定電腦本身所連的連接埠，腳本也會拒絕。STP 開著時，迴路可能先被 STP 擋下。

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

### 9b92a3a 新功能實測（2026-12-03，三台 SR-S25G2206F）
- **刷寫**：三台皆由 8bb1020 經網頁升級至 9b92a3a。每台約 1 分鐘恢復連線，啟動設定都保留。
- **QoS（通過）**：開機預設值：PRI_WEIGHT、PORT_WEIGHT_SEL、PORT_PRI、PORT_PRI_DUP、DSCP 對應皆為 0；802.1p 對應、QID_TO_PRI 與每埠的 queue 對應皆為 0x76543210。`qos pri 2 5` 之後，PORT_PRI 與 PORT_PRI_DUP 都讀回 0x00028000；`qos 1p` 讀回正確。測後已還原。
- **SNMP（通過）**：v1／v2c GET 正常。錯誤的 community 不回應，SET 回 notWritable（17）。走訪 79 個物件，順序嚴格遞增，最後回 endOfMibView。2.5G 埠的 ifSpeed 為 2500000000，與電腦網卡相符；ifInOctets 隨流量增加。18 個 varbind 的請求回 tooBig。sysObjectID 為 0.0。
- **MAC 老化（部分）**：在主網路上的交換器（學到 31 個 MAC）做對照：
  - `l2 age 10`（暫存器 0x32）時，2 分鐘內有 8 個 MAC 被老化，之後又重新學到；最早在 3 秒時就有一個消失。
  - `l2 age 300`（暫存器 0x5dc）時，2 分鐘內沒有任何 MAC 消失。
  - 由此可知設定確實生效，而且 10 秒的老化時間是秒級。主機一直在發封包，所以沒能量出確切倍數。
- **迴路偵測（通過，2026-12-04）**：在 .199 用一條線接 port 2 與 port 3。
  - STP 開著時，RSTP 自己就把 port 3 擋下（backup）。
  - 設定 `loopdet interval 2`、`recover 0` 後執行 `stp off`：兩次測試分別在 2.3 秒和 1.8 秒內封鎖 port 3，可見探測框確實送達 CPU。
  - 封鎖期間維持 10 秒：port 2、3 各只多約 5 個封包，管理網頁持續回應（38–68 ms）。
  - 測試時另在 port 2、3 開了 100 pps 的廣播／多播 storm control 當保險；測後 STP、迴路偵測、storm control 都已還原。
- **尚未實測**：port security 達到上限後的動作。

## 變更歷史
| 日期 | 內容 |
|------|------|
| 2026-12-04 | 右側 SFP 的 1G／2.5G 模組 CRC 錯誤修正 |
| 2026-12-04 | DHCP 租約失效時退回備援 IP 192.168.1.199 |
| 2026-12-04 | 實測紀錄新增迴路偵測結果 |
| 2026-12-03 | 實測紀錄新增 9b92a3a 的 QoS、SNMP、MAC 老化結果；更新各節的未驗證項目 |
| 2026-12-03 | 新增「實機驗證腳本」一節（`tools/hwcheck.py`） |
| 2026-12-03 | 表格補上 5cbafdc 至 3de183f 的改動；新增「新功能用法（尚未在實機驗證）」一節；刷完後的預設值補充新功能預設值 |

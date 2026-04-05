# System Resource Monitor (C++)

システムリソースを監視するCLIツールです。CPU使用率、メモリ使用量、ディスク使用量、ネットワーク統計をリアルタイムで表示します。

## 特徴

- **CPU監視**: 使用率、コア数、周波数
- **メモリ監視**: 使用量、空き容量、キャッシュ
- **ディスク監視**: 全マウントポイントの使用状況
- **ネットワーク監視**: 送受信バイト数、転送速度
- **リアルタイム監視**: 継続的な監視モード
- **複数出力形式**: テキスト、コンパクト、JSON

## 必要条件

- macOS 10.12+
- C++17対応コンパイラ (clang++ または g++)
- macOSシステムフレームワーク

## インストール

```bash
# リポジトリをクローン
git clone https://github.com/yourusername/system-monitor-cpp.git
cd system-monitor-cpp

# ビルド
chmod +x build.sh
./build.sh
```

## 使用方法

### 基本的な使用法

```bash
# 現在のシステムリソースを表示
./build/system-monitor

# コンパクト形式で表示
./build/system-monitor --format compact

# JSON形式で出力
./build/system-monitor --format json

# 結果をファイルに保存
./build/system-monitor --output report.json
```

### 継続監視モード

```bash
# 2秒間隔で継続監視
./build/system-monitor --monitor

# 1秒間隔で監視
./build/system-monitor --monitor --interval 1

# コンパクト形式で監視
./build/system-monitor --monitor --format compact
```

## 出力例

### テキスト形式
```
System Resource Monitor
==================================================
CPU Information:
  Usage: 45.2%
  Logical Cores: 8
  Physical Cores: 4
  Frequency: 2400MHz

Memory Information:
  Total: 16.00 GB
  Used: 8.50 GB
  Available: 7.50 GB
  Usage: 53.1%

Disk Information:
  /:
    Total: 250.00 GB
    Used: 120.00 GB
    Free: 130.00 GB
    Usage: 48.0%

Network Information:
  Bytes Sent: 150.25 MB
  Bytes Received: 850.75 MB
  Current Send Rate: 25 KB/s
  Current Receive Rate: 150 KB/s
```

### コンパクト形式
```
System Resource Monitor
==================================================
CPU: 45.2% (8 cores)
Memory: 8.50GB/16.00GB (53.1%)
Disk (/): 120.00GB/250.00GB (48.0%)
Network: ↓150KB/s ↑25KB/s
```

### JSON形式
```json
{
  "timestamp": 1640995200,
  "cpu": {
    "usage_percent": 45.2,
    "count_logical": 8,
    "count_physical": 4,
    "frequency_mhz": 2400.0
  },
  "memory": {
    "total_gb": 16.0,
    "used_gb": 8.5,
    "available_gb": 7.5,
    "usage_percent": 53.1,
    "cached_gb": 2.1
  },
  "disk": {
    "/": {
      "total_gb": 250.0,
      "used_gb": 120.0,
      "free_gb": 130.0,
      "usage_percent": 48.0,
      "filesystem": "/dev/disk1s1"
    }
  },
  "network": {
    "bytes_sent_total": 157705830,
    "bytes_recv_total": 892338176,
    "bytes_sent_per_sec": 25600,
    "bytes_recv_per_sec": 153600,
    "packets_sent": 125000,
    "packets_recv": 890000
  }
}
```

## コマンドラインオプション

| オプション | 説明 | デフォルト |
|------------|------|------------|
| `--format`, `-f` | 出力形式 (text/compact/json) | text |
| `--monitor`, `-m` | 継続監視モード | 無効 |
| `--interval`, `-i` | 監視間隔（秒） | 2.0 |
| `--output`, `-o` | 出力ファイルパス | stdout |

## 監視対象リソース

### CPU
- 使用率（パーセント） - `top`コマンドから取得
- 論理コア数 - `hw.logicalcpu` sysctl
- 物理コア数 - `hw.physicalcpu` sysctl
- 現在の周波数 - `hw.cpufrequency` sysctl

### メモリ
- 総容量 - `hw.memsize` sysctl
- 使用容量 - Mach VM統計から計算
- 空き容量 - Mach VM統計から計算
- 使用率 - 使用容量/総容量
- キャッシュ容量 - 非アクティブページ

### ディスク
- 全マウントポイントの情報 - `df`コマンドから取得
- 総容量、使用容量、空き容量
- 使用率
- ファイルシステムタイプ

### ネットワーク
- 総送信バイト数 - `ifconfig`から取得
- 総受信バイト数 - `ifconfig`から取得
- 現在の送信速度 - 時間差分計算
- 現在の受信速度 - 時間差分計算
- パケット数 - `netstat`から取得

## 実装の詳細

### macOSシステムAPIの使用

- **sysctl**: カーネルパラメータ取得 (CPU情報、メモリサイズ、起動時間)
- **Mach VM API**: メモリ統計取得 (`host_statistics64`, `vm_statistics64_data_t`)
- **CoreFoundation/IOKit**: システム情報取得
- **コマンド実行**: `top`, `df`, `uptime`, `who`, `netstat`, `ifconfig` などのシステムコマンド

### リアルタイム監視

継続監視モードでは前回の測定値との差分を計算して、現在の転送速度などを算出します。

## ビルドシステム

`build.sh`スクリプトが自動的に以下の処理を行います：

1. コンパイラ検出 (clang++ → g++)
2. 必要なフレームワークのリンク
3. 最適化オプションの適用
4. 実行ファイルの生成

## ライセンス

MIT License

## 作者

Yusuke
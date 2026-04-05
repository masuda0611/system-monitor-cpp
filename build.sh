#!/bin/bash

# System Monitor Build Script (C++版)
# macOS対応

set -e

echo "🔨 Building System Monitor (C++版)..."

# コンパイラ検出
if command -v clang++ &> /dev/null; then
    COMPILER="clang++"
    echo "📦 コンパイラ: clang++"
elif command -v g++ &> /dev/null; then
    COMPILER="g++"
    echo "📦 コンパイラ: g++"
else
    echo "❌ Error: No C++ compiler found (clang++ or g++)"
    exit 1
fi

# ビルドディレクトリ作成
mkdir -p build

# コンパイル
echo "⏳ コンパイル中..."
$COMPILER -std=c++17 -O2 -Wall -Wextra \
    -framework CoreFoundation \
    -framework IOKit \
    -framework SystemConfiguration \
    src/main.cpp \
    -o build/system-monitor

echo "✅ ビルド完了!"
echo "📍 実行ファイル: ./build/system-monitor"
echo ""
echo "実行例:"
echo "  ./build/system-monitor"
echo "  ./build/system-monitor --format compact"
echo "  ./build/system-monitor --monitor"
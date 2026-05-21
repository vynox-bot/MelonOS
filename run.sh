#!/usr/bin/env bash
set -e

# ── Defaults ──────────────────────────────────────────────────────────────────
RAM="1G"
AUDIO=0
DEFAULT=0

# ── Argument parsing ──────────────────────────────────────────────────────────
while [[ $# -gt 0 ]]; do
    case "$1" in
        -d|--default)
            DEFAULT=1
            shift
            ;;
        -a|--audio)
            AUDIO=1
            shift
            ;;
        -r|--ram)
            if [[ -z "$2" ]]; then
                echo "Error: --ram requires a value (e.g. 256M, 512M, 1G, 2G)"
                exit 1
            fi
            RAM="$2"
            shift 2
            ;;
        *)
            echo "Usage: ./run.sh [options]"
            echo ""
            echo "  (no args)        Interactive — choose RAM and audio"
            echo "  -d, --default    Run with defaults (1G RAM, no audio)"
            echo "  -r, --ram <val>  Set RAM (e.g. 256M, 512M, 1G, 2G)"
            echo "  -a, --audio      Enable AC97 audio"
            exit 1
            ;;
    esac
done

# ── Interactive prompts (only when no flags given) ────────────────────────────
if [[ $DEFAULT -eq 0 && $AUDIO -eq 0 && "$RAM" == "1G" && $# -eq 0 ]]; then
    echo "┌─────────────────────────────────┐"
    echo "│         MelonOS Launcher        │"
    echo "└─────────────────────────────────┘"
    echo ""

    read -rp "  RAM amount (default: 1G, e.g. 256M / 512M / 1G / 2G): " ram_input
    if [[ -n "$ram_input" ]]; then
        RAM="$ram_input"
    fi

    read -rp "  Enable audio? (y/N): " audio_input
    if [[ "$audio_input" =~ ^[Yy]$ ]]; then
        AUDIO=1
    fi

    echo ""
fi

# ── Build ─────────────────────────────────────────────────────────────────────
make clean
make -j$(nproc)

# ── Detect WSL for audio setup ────────────────────────────────────────────────
QEMU_AUDIO_FLAGS=""
QEMU_PRERUN=""

if [[ $AUDIO -eq 1 ]]; then
    if grep -qi microsoft /proc/version 2>/dev/null; then
        # WSL2 — use PulseAudio
        QEMU_PRERUN="env -u PULSE_SERVER pulseaudio --start --daemonize=yes --exit-idle-time=-1 2>/dev/null; true"
        QEMU_AUDIO_FLAGS="-audiodev pa,id=snd0 -machine pc,pcspk-audiodev=snd0 -device AC97,audiodev=snd0"
    else
        # Native Linux
        QEMU_AUDIO_FLAGS="-audiodev pa,id=snd0 -machine pc,pcspk-audiodev=snd0 -device AC97,audiodev=snd0"
    fi
fi

echo "  Launching MelonOS — RAM: $RAM | Audio: $([ $AUDIO -eq 1 ] && echo on || echo off)"
echo ""

if [[ -n "$QEMU_PRERUN" ]]; then
    eval "$QEMU_PRERUN"
fi

qemu-system-x86_64 \
    -drive format=raw,file=melon.img \
    -m "$RAM" \
    -cpu qemu64,rdrand=on \
    -display gtk,zoom-to-fit=off \
    -netdev user,id=net0 -device rtl8139,netdev=net0 \
    -object filter-dump,id=f1,netdev=net0,file=/tmp/dhcp.pcap \
    $QEMU_AUDIO_FLAGS
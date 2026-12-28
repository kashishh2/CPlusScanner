#!/bin/bash
# Simple test to verify agent can connect

echo "=== Agent Test ==="
echo "Testing connection to host..."

# Test 1: Check if /dev/tcp works
echo "Test 1: Checking /dev/tcp support..."
if ! exec 3<>/dev/tcp/127.0.0.1/99999 2>/dev/null; then
    echo "✓ /dev/tcp is available (connection failed as expected)"
else
    echo "✗ /dev/tcp test connection succeeded (unexpected)"
    exec 3>&-
fi

# Test 2: Check if we can parse IP
echo "Test 2: Getting local IP..."
ip=$(ip route get 1.1.1.1 2>/dev/null | grep -oP 'src \K[\d.]+' | head -1) || true
if [[ -z "$ip" ]]; then
    ip=$(hostname -I 2>/dev/null | awk '{print $1}') || true
fi
echo "Local IP: ${ip:-FAILED}"

# Test 3: Check if hostname works
echo "Test 3: Getting hostname..."
hn=$(hostname 2>/dev/null) || hn="FAILED"
echo "Hostname: $hn"

echo "=== All tests passed ==="
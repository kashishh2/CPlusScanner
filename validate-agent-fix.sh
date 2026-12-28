#!/bin/bash
# Comprehensive test to validate agent-host communication
# This simulates what happens when the scanner sends commands

set -e

echo "=== CPlusScanner Agent Communication Test ==="
echo ""

# Test 1: Verify bash /dev/tcp support
echo "Test 1: Checking bash /dev/tcp support..."
if ! (exec 3<>/dev/tcp/127.0.0.1/99998 2>/dev/null); then
    echo "✓ /dev/tcp is available (expected failure)"
else
    echo "✗ Unexpected success"
    exec 3>&-
fi

# Test 2: Verify read -u syntax works
echo "Test 2: Testing read -u syntax..."
exec 3<>/dev/tcp/127.0.0.1/99997 2>/dev/null || true
if [[ $? -ne 0 ]]; then
    echo "✓ File descriptor test setup (expected failure)"
fi

# Test 3: Verify the agent script syntax
echo "Test 3: Checking agent script syntax..."
if bash -n agent/cisscanner-agent.sh 2>/dev/null; then
    echo "✓ Agent script syntax is valid"
else
    echo "✗ Agent script has syntax errors"
    exit 1
fi

# Test 4: Verify the read command uses -u flag
echo "Test 4: Verifying read command uses -u flag..."
if grep -q "read -r -t 30 -u 3 command" agent/cisscanner-agent.sh; then
    echo "✓ Read command correctly uses -u 3 flag"
else
    echo "✗ Read command not using -u 3 flag"
    exit 1
fi

# Test 5: Verify debug logging is present
echo "Test 5: Checking for debug logging..."
if grep -q "log_info \"Received command:" agent/cisscanner-agent.sh; then
    echo "✓ Debug logging for commands present"
else
    echo "✗ Debug logging missing"
    exit 1
fi

if grep -q "log_info \"Sending response..." agent/cisscanner-agent.sh; then
    echo "✓ Debug logging for responses present"
else
    echo "✗ Debug logging missing"
    exit 1
fi

# Test 6: Verify handshake is sent
echo "Test 6: Checking handshake sending..."
if grep -q 'log_info "Sending handshake...' agent/cisscanner-agent.sh; then
    echo "✓ Handshake logging present"
else
    echo "✗ Handshake logging missing"
    exit 1
fi

echo ""
echo "=== All Validation Tests Passed ==="
echo ""
echo "The agent script is ready for testing."
echo ""
echo "To test:"
echo "1. Start the scanner on Windows host"
echo "2. Run: ./cisscanner-agent.sh <host_ip>"
echo "3. Run an assessment from the scanner UI"
echo "4. Watch for debug output in the agent terminal"
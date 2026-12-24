#!/bin/sh
# Starts a recording that keeps running after the terminal or app is closed.
# Usage: scripts/record_detached.sh [recorder options]      e.g. --seconds 86400
# The Mac must stay powered with its lid open; idle sleep is prevented.
set -e
cd "$(dirname "$0")/.."
mkdir -p data
name="data/run-$(date -u +%Y%m%dT%H%M%SZ)-$$"
cp build/recorder "$name.bin"   # a private copy, so rebuilding cannot disturb it
/usr/bin/perl -MPOSIX -e '
    my $name = shift;
    exit 0 if fork;
    POSIX::setsid();
    $SIG{HUP} = "IGNORE";
    open STDIN, "<", "/dev/null"; open STDOUT, ">", "$name.log"; open STDERR, ">&", \*STDOUT;
    open my $f, ">", "$name.pid"; print $f "$$\n"; close $f;
    exec "/usr/bin/caffeinate", "-i", "./$name.bin", @ARGV;
' "$name" "$@"
echo "started; log: $name.log"
echo "stop it with: pkill -INT -f $name.bin"

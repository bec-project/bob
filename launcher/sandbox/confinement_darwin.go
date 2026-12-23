package sandbox

import (
	"errors"
	"fmt"
	"net"
	"os"
	"strconv"
	"syscall"
)

// verifySandboxConfinement runs before OpenCode. macOS shows no Seatbelt status a process could
// read, so the helper tries what srt's profile must refuse; each probe touches nothing that
// matters if it were allowed.
func verifySandboxConfinement() error {
	if err := runConfinementProbe(); err != nil {
		return fmt.Errorf("sandbox confinement probe failed; refusing to start OpenCode: %w", err)
	}
	return nil
}

// runConfinementProbe requires srt's macOS profile: no network but srt's proxies and loopback,
// no Unix socket connections, and neither reads nor writes outside the sandbox's own folders.
func runConfinementProbe() error {
	if err := errors.Join(checkNoNetwork(syscall.EPERM), checkHidden("/etc/passwd", syscall.EPERM)); err != nil {
		return err
	}
	unix, err := net.Dial("unixgram", "/var/run/syslog")
	if err == nil {
		unix.Close()
	}
	if !errors.Is(err, syscall.EPERM) {
		return fmt.Errorf("a connection to /var/run/syslog returned %v, expected EPERM", err)
	}
	path := "/private/var/tmp/bob-confinement-probe-" + strconv.Itoa(os.Getpid())
	file, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o600)
	if err == nil {
		file.Close()
		os.Remove(path)
	}
	if !errors.Is(err, syscall.EPERM) {
		return fmt.Errorf("creating %s returned %v, expected EPERM", path, err)
	}
	return nil
}

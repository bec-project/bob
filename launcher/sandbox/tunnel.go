package sandbox

import (
	"context"
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"os/exec"
	"os/signal"
	"syscall"
	"time"
)

// sandbox-runtime gives the sandbox no network and has no way in: nothing outside can reach a
// server inside. bob-manager makes the app's way in outside: a listening Unix socket it hands to
// the sandbox as standard input, which srt passes on to the command it runs (srt's filter refuses
// creating Unix sockets, not accepting on an inherited one), and a TCP listener it forwards to
// that socket. The helper accepts there and pipes each connection to OpenCode on the sandbox's
// own loopback. Never hand the sandbox a TCP or UDP socket made outside: it belongs to the host's
// network, and the sandbox could reconnect it anywhere the host reaches.

// tunnelDialTimeout bounds one connection attempt through a tunnel.
const tunnelDialTimeout = 10 * time.Second

// serveTunnel pipes each connection accepted on listener to one made by dial, until the
// listener is closed.
func serveTunnel(listener net.Listener, dial func(context.Context) (net.Conn, error)) {
	for {
		conn, err := listener.Accept()
		if errors.Is(err, net.ErrClosed) {
			return
		}
		if err != nil {
			// Any other error passes, such as too many open files once connections close.
			time.Sleep(100 * time.Millisecond)
			continue
		}
		go func() {
			ctx, cancel := context.WithTimeout(context.Background(), tunnelDialTimeout)
			defer cancel()
			peer, err := dial(ctx)
			if err != nil {
				conn.Close()
				return
			}
			pipe(conn, peer)
		}()
	}
}

// pipe copies both ways until both directions end, passing on half-closes, then closes both.
func pipe(a, b net.Conn) {
	done := make(chan struct{}, 2)
	copyHalf := func(to, from net.Conn) {
		io.Copy(to, from)
		if closer, ok := to.(interface{ CloseWrite() error }); ok {
			closer.CloseWrite()
		} else {
			to.Close()
		}
		done <- struct{}{}
	}
	go copyHalf(a, b)
	go copyHalf(b, a)
	<-done
	<-done
	a.Close()
	b.Close()
}

func dialTCP(address string) func(context.Context) (net.Conn, error) {
	return func(ctx context.Context) (net.Conn, error) {
		var dialer net.Dialer
		return dialer.DialContext(ctx, "tcp", address)
	}
}

func dialUnix(path string) func(context.Context) (net.Conn, error) {
	return func(ctx context.Context) (net.Conn, error) {
		var dialer net.Dialer
		return dialer.DialContext(ctx, "unix", path)
	}
}

// errNotUnixWayIn refuses a way in that is not a Unix socket.
var errNotUnixWayIn = errors.New("the app's way in must be a Unix socket, never one of the host's network")

// sandboxServerSocket is the run directory's socket file for the app's way in.
const sandboxServerSocket = "server.sock"

// srtLongestSocket is as long as the longest name sandbox-runtime 0.0.81 gives a socket in its
// temporary folder: its network bridge's claude-socks-<16 hex digits>.sock.
const srtLongestSocket = "claude-socks-0123456789abcdef.sock"

// RunSandboxHelper runs in the sandbox, in place of OpenCode: it checks the sandbox's
// confinement, serves the app's way in where it gets one (the listening Unix socket on standard
// input, on Linux), then runs command, OpenCode, and exits with it. Where standard input is not the
// way in (on macOS), command ends once standard input does.
func RunSandboxHelper(command []string) error {
	if len(command) == 1 && command[0] == confinementProbeCommand {
		if err := runConfinementProbe(); err != nil {
			return err
		}
		_, err := os.Stdout.WriteString(confinementProbeSuccess)
		return err
	}
	if len(command) == 0 {
		return errors.New("no command for the sandbox helper")
	}
	if err := hideFromSandbox(); err != nil {
		return fmt.Errorf("keep the app's way in from the sandbox: %w", err)
	}
	listener, err := wayInFromStdin()
	if err != nil {
		return err
	}
	if listener != nil {
		defer listener.Close()
	}
	if err := verifySandboxConfinement(); err != nil {
		return err
	}
	if listener != nil {
		go serveTunnel(listener, dialTCP(sandboxServer))
	}

	cmd := exec.Command(command[0], command[1:]...)
	cmd.Env = sandboxCommandEnvironment(os.Environ())
	cmd.Stdin, cmd.Stdout, cmd.Stderr = nil, os.Stdout, os.Stderr
	if err := cmd.Start(); err != nil {
		return fmt.Errorf("start OpenCode: %w", err)
	}
	if listener == nil {
		go endWithInput(os.Stdin, cmd.Process)
	}
	signals := make(chan os.Signal, 1)
	signal.Notify(signals, syscall.SIGTERM, syscall.SIGINT)
	go func() {
		for sig := range signals {
			cmd.Process.Signal(sig)
		}
	}()
	return cmd.Wait()
}

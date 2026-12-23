package sandbox

import (
	"context"
	"errors"
	"os"
	"os/exec"
	"path/filepath"
	"runtime"
	"strconv"
	"syscall"
	"testing"
	"time"
)

func TestInputEndsAProcess(t *testing.T) {
	previous := inputGrace
	inputGrace = 300 * time.Millisecond
	t.Cleanup(func() { inputGrace = previous })
	for name, test := range map[string]struct {
		script string
		signal syscall.Signal
	}{
		"on SIGTERM":               {"echo; exec sleep 60", syscall.SIGTERM},
		"although it ignores that": {"trap '' TERM; echo; exec sleep 60", syscall.SIGKILL},
	} {
		t.Run(name, func(t *testing.T) {
			input, manager, err := os.Pipe()
			if err != nil {
				t.Fatal(err)
			}
			defer input.Close()
			cmd := exec.Command("/bin/sh", "-c", test.script)
			ready, err := cmd.StdoutPipe()
			if err != nil {
				t.Fatal(err)
			}
			if err := cmd.Start(); err != nil {
				t.Fatal(err)
			}
			if _, err := ready.Read(make([]byte, 1)); err != nil {
				t.Fatal(err)
			}
			done := make(chan struct{})
			go func() {
				endWithInput(input, cmd.Process)
				close(done)
			}()
			defer func() {
				manager.Close()
				<-done
			}()
			time.Sleep(2 * inputGrace)
			if err := cmd.Process.Signal(syscall.Signal(0)); err != nil {
				t.Fatalf("the process ended before its input: %v", err)
			}
			manager.Close()
			timer := time.AfterFunc(10*time.Second, func() { cmd.Process.Kill() })
			defer timer.Stop()
			var exit *exec.ExitError
			began := time.Now()
			if err := cmd.Wait(); !errors.As(err, &exit) || exit.Sys().(syscall.WaitStatus).Signal() != test.signal || time.Since(began) > 9*time.Second {
				t.Fatalf("the process ended with %v after %s, want %s", err, time.Since(began), test.signal)
			}
		})
	}
}

// TestGroupStarter is not a test: it is the bob-manager that TestGroupEndsWithBobManager kills.
func TestGroupStarter(t *testing.T) {
	started := os.Getenv("BOB_GROUP_STARTER")
	if started == "" {
		t.Skip("helper process")
	}
	cmd := exec.Command("sleep", "60")
	if err := startGroup(cmd, func(error) {}); err != nil {
		t.Fatal(err)
	}
	if err := os.WriteFile(started+".new", []byte(strconv.Itoa(cmd.Process.Pid)), 0o600); err != nil {
		t.Fatal(err)
	}
	if err := os.Rename(started+".new", started); err != nil {
		t.Fatal(err)
	}
	time.Sleep(time.Minute)
}

func TestGroupEndsWithBobManager(t *testing.T) {
	if runtime.GOOS != "linux" {
		t.Skip("only Linux signals the end of a parent")
	}
	started := filepath.Join(t.TempDir(), "started")
	manager := exec.Command(os.Args[0], "-test.run=^TestGroupStarter$")
	manager.Env = append(os.Environ(), "BOB_GROUP_STARTER="+started)
	if err := manager.Start(); err != nil {
		t.Fatal(err)
	}
	t.Cleanup(func() {
		manager.Process.Kill()
		manager.Wait()
	})
	deadline := time.Now().Add(20 * time.Second)
	var group []byte
	for len(group) == 0 {
		if time.Now().After(deadline) {
			t.Fatal("no process was started")
		}
		time.Sleep(20 * time.Millisecond)
		group, _ = os.ReadFile(started)
	}
	pid, err := strconv.Atoi(string(group))
	if err != nil {
		t.Fatal(err)
	}
	ended := func() bool {
		exited, err := inspectHostMCPGroup(context.Background(), pid)
		if err != nil {
			t.Fatal(err)
		}
		return exited
	}
	// The process must follow bob-manager, not a thread of it that happens to end.
	time.Sleep(500 * time.Millisecond)
	if ended() {
		t.Fatal("the process ended before bob-manager")
	}
	if err := manager.Process.Kill(); err != nil {
		t.Fatal(err)
	}
	for !ended() {
		if time.Now().After(deadline) {
			syscall.Kill(-pid, syscall.SIGKILL)
			t.Fatal("the process outlived bob-manager")
		}
		time.Sleep(20 * time.Millisecond)
	}
}

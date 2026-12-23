package sandbox

import (
	"io"
	"os"
	"os/exec"
	"runtime"
	"syscall"
	"time"
)

// startGroup starts cmd in a process group of its own and calls exited with the result of its Wait.
//
// bob-manager stops what it started, but it can die before it does. Nobody could then stop the
// agent, which would go on calling MCP tools, and a host MCP server would keep its port from the
// next bob. On Linux the kernel therefore ends cmd with bob-manager (see endWithManager); on macOS
// the sandbox helper does it for OpenCode (see endWithInput).
func startGroup(cmd *exec.Cmd, exited func(error)) error {
	cmd.SysProcAttr = &syscall.SysProcAttr{Setpgid: true}
	endWithManager(cmd.SysProcAttr)
	started := make(chan error)
	go func() {
		// Linux takes the end of the thread that started cmd for the end of bob-manager.
		runtime.LockOSThread()
		defer runtime.UnlockOSThread()
		err := cmd.Start()
		started <- err
		if err == nil {
			exited(cmd.Wait())
		}
	}()
	return <-started
}

// inputGrace is how long endWithInput gives a process to end on SIGTERM; tests shorten it.
var inputGrace = 5 * time.Second

// endWithInput ends process once input ends: a pipe whose other end bob-manager holds open and
// never writes to, so it ends with bob-manager, however that died.
func endWithInput(input io.Reader, process *os.Process) {
	io.Copy(io.Discard, input)
	process.Signal(syscall.SIGTERM)
	time.Sleep(inputGrace)
	process.Kill()
}

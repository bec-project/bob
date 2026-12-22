//go:build !linux

package sandbox

// hideFromSandbox does nothing on macOS, where the helper holds no way in to protect.
func hideFromSandbox() error { return nil }

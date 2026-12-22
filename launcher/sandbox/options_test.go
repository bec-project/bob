package sandbox

import (
	"fmt"
	"os"
	"path/filepath"
	"strings"
	"testing"
)

func TestBindAddressDefaultsToLoopback(t *testing.T) {
	if got := DefaultOptions().BindAddress; got != "127.0.0.1" {
		t.Fatalf("default bind address = %q, want loopback", got)
	}
	root := t.TempDir()
	if err := os.WriteFile(filepath.Join(root, "bwrap"), []byte("#!/bin/sh\nexit 1\n"), 0o700); err != nil {
		t.Fatal(err)
	}
	t.Setenv("PATH", root)
	for _, test := range []struct{ address, want string }{
		{"", "127.0.0.1"},
		{"127.0.0.1", "127.0.0.1"},
		{"0.0.0.0", "0.0.0.0"},
		{"::1", "::1"},
	} {
		options := DefaultOptions()
		options.BaseURL = "https://example.invalid/v1"
		options.Home = filepath.Join(root, "home")
		options.BindAddress = test.address
		resolved, err := getResolvedOptions(options)
		if err != nil {
			t.Fatal(err)
		}
		if resolved.BindAddress != test.want {
			t.Errorf("bind address %q resolved to %q, want %q", test.address, resolved.BindAddress, test.want)
		}
	}
}

func TestLaunchNameTellsNothingOfThePassword(t *testing.T) {
	options, _ := fakeSandbox(t)
	first, err := getResolvedOptions(options)
	if err != nil {
		t.Fatal(err)
	}
	second, err := getResolvedOptions(options)
	if err != nil {
		t.Fatal(err)
	}
	prefix := fmt.Sprintf("bob-%d-", os.Getuid())
	suffix, ok := strings.CutPrefix(first.name, prefix)
	if !ok || len(suffix) != 8 || first.name == second.name {
		t.Fatalf("launch names %q and %q, want %s and 8 digits that differ", first.name, second.name, prefix)
	}
	if len(first.password) != 48 || first.password == second.password || strings.Contains(first.password, suffix) {
		t.Fatal("the launch name carries a part of the server password, or the password is not a new one of 48 digits")
	}
}

func TestEndpointValidation(t *testing.T) {
	for _, endpoint := range []string{"", "ftp://example.com", "https://user:secret@example.com", "https://example.com:70000", "https://example.com:0", "https://example.com/#fragment"} {
		if _, err := getEndpoint(endpoint); err == nil {
			t.Fatalf("accepted %q", endpoint)
		}
	}
}

func TestEndpointHosts(t *testing.T) {
	const thisMachine, fullName = "name this machine as localhost or 127.0.0.1", "with its domain"
	for host, want := range map[string]string{
		"localhost":               "",
		"LocalHost":               "",
		"127.0.0.1":               "",
		"ai.example":              "",
		"AI.Example":              "",
		"localhosting.example":    "",
		"192.0.2.7":               "",
		"[2001:db8::7]":           "",
		"127.0.0.2":               thisMachine,
		"[::1]":                   thisMachine,
		"localhost4":              thisMachine,
		"localhost.localdomain":   thisMachine,
		"localhost4.localdomain4": thisMachine,
		"LOCALHOST6.localdomain6": thisMachine,
		"mcp.localhost":           thisMachine,
		"ai-gateway":              fullName,
		"ai.example.":             fullName,
	} {
		input := DefaultOptions()
		input.BaseURL = "http://" + host + ":8000/v1"
		err := input.validate()
		if (err == nil) != (want == "") || err != nil && (!strings.Contains(err.Error(), want) || !strings.Contains(err.Error(), "provider.base_url")) {
			t.Errorf("provider host %s: %v, want %q", host, err, want)
		}
		input.BaseURL = "http://example.invalid/v1"
		input.MCPServers = map[string]MCPServer{"bec": {URL: "http://" + host + ":8000/mcp"}}
		err = input.validate()
		if (err == nil) != (want == "") || err != nil && (!strings.Contains(err.Error(), want) || !strings.Contains(err.Error(), "mcp.bec")) {
			t.Errorf("MCP host %s: %v, want %q", host, err, want)
		}
	}
}

func TestNamedMCPValidation(t *testing.T) {
	for _, test := range []struct {
		name   string
		server MCPServer
	}{
		{"bec_mcp", MCPServer{}},
		{"bec_mcp", MCPServer{URL: "ftp://example.invalid/mcp"}},
		{"bec_mcp", MCPServer{URL: "http://example.invalid/mcp", Plugin: "Bec"}},
		{"bec_mcp", MCPServer{URL: "http://example.invalid/mcp", Plugin: "../bec"}},
		{"bec_mcp", MCPServer{Plugin: "bec"}},
	} {
		input := DefaultOptions()
		input.BaseURL = "http://example.invalid/v1"
		input.MCPServers = map[string]MCPServer{test.name: test.server}
		if err := input.validate(); err == nil {
			t.Errorf("accepted invalid MCP server %q", test.name)
		}
	}
	input := DefaultOptions()
	input.BaseURL = "http://example.invalid/v1"
	input.MCPServers = map[string]MCPServer{"bob": {URL: "http://example.invalid/mcp"}}
	if err := input.validate(); err != nil {
		t.Fatal(err)
	}
	input.MCPServers = map[string]MCPServer{"bec_mcp": {URL: "http://example.invalid/mcp", Plugin: "bec"}}
	if err := input.validate(); err != nil {
		t.Fatal(err)
	}
}

func TestMCPServerNames(t *testing.T) {
	for name, want := range map[string]string{
		"bec":       "",
		"BEC-sim_2": "",
		"planner":   "",
		"":          "a server name can only have letters",
		"  ":        "a server name can only have letters",
		"bad\x00":   "a server name can only have letters",
		"bec.sim":   "a server name can only have letters",
		"bec sim":   "a server name can only have letters",
		"*":         "a server name can only have letters",
		"plan":      "plan_enter",
		"doom":      "doom_loop",
		"external":  "external_directory",
		"workflow":  "workflow_tool_approval",
	} {
		input := DefaultOptions()
		input.BaseURL = "http://example.invalid/v1"
		input.MCPServers = map[string]MCPServer{name: {URL: "http://example.invalid/mcp"}}
		err := input.validate()
		if (err == nil) != (want == "") || err != nil && !strings.Contains(err.Error(), want) {
			t.Errorf("server name %q: %v, want %q", name, err, want)
		}
	}
}

func TestHostMCPValidation(t *testing.T) {
	for _, server := range []MCPServer{
		{HostCommand: []string{"python3"}},
		{URL: "http://127.0.0.1:19000/mcp", HostCommand: []string{" "}},
		{URL: "http://127.0.0.1:19000/mcp", HostCommand: []string{"python3", "bad\x00arg"}},
		{URL: "http://example.invalid/mcp", HostCommand: []string{"python3"}},
		{URL: "http://127.0.0.2:19000/mcp", HostCommand: []string{"python3"}},
		{URL: "http://[::1]:19000/mcp", HostCommand: []string{"python3"}},
	} {
		if err := server.validate(); err == nil {
			t.Fatal("accepted invalid host MCP configuration")
		}
	}
	for _, url := range []string{"http://127.0.0.1:19000/mcp", "http://localhost:19000/mcp"} {
		if err := (MCPServer{URL: url, HostCommand: []string{"python3"}}).validate(); err != nil {
			t.Fatalf("%s: %v", url, err)
		}
	}
}

func TestModelLimitValidation(t *testing.T) {
	for _, limits := range [][2]int{{0, 0}, {262144, 0}, {262144, 32768}, {262144, 262143}, {2, 1}} {
		input := DefaultOptions()
		input.BaseURL = "http://example.invalid/v1"
		input.ContextLimit, input.OutputLimit = limits[0], limits[1]
		if err := input.validate(); err != nil {
			t.Errorf("rejected valid limits %v: %v", limits, err)
		}
	}
	for _, test := range []struct {
		limits [2]int
		want   string
	}{
		{[2]int{-1, 0}, "provider.context_limit must not be negative"},
		{[2]int{-262144, 32768}, "provider.context_limit must not be negative"},
		{[2]int{0, -1}, "provider.output_limit must not be negative"},
		{[2]int{262144, -1}, "provider.output_limit must not be negative"},
		{[2]int{0, 32768}, "provider.output_limit requires provider.context_limit"},
		{[2]int{32768, 32768}, "provider.output_limit must be smaller than provider.context_limit"},
		{[2]int{32768, 65536}, "provider.output_limit must be smaller than provider.context_limit"},
	} {
		input := DefaultOptions()
		input.BaseURL = "http://example.invalid/v1"
		input.ContextLimit, input.OutputLimit = test.limits[0], test.limits[1]
		if err := input.validate(); err == nil || err.Error() != test.want {
			t.Errorf("limits %v returned %v, want %q", test.limits, err, test.want)
		}
		// Launch preparation must reject them before any command runs.
		if _, err := getResolvedOptions(input); err == nil || err.Error() != test.want {
			t.Errorf("resolved limits %v returned %v, want %q", test.limits, err, test.want)
		}
	}
}

func TestModelLimitDefaultsOutput(t *testing.T) {
	for _, test := range []struct{ context, output, wantContext, wantOutput int }{
		{0, 0, 0, 0},
		{262144, 0, 262144, 32768},
		{131072, 0, 131072, 32768},
		{65536, 0, 65536, 16384},
		{1000, 0, 1000, 250},
		{262144, 8192, 262144, 8192},
		{262144, 65536, 262144, 65536},
	} {
		input := Options{ContextLimit: test.context, OutputLimit: test.output}
		if context, output := input.modelLimit(); context != test.wantContext || output != test.wantOutput {
			t.Errorf("limits (%d, %d) resolved to (%d, %d), want (%d, %d)", test.context, test.output, context, output, test.wantContext, test.wantOutput)
		}
	}
}

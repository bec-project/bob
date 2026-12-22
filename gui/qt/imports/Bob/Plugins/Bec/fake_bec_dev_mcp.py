"""A stand-in DEV-mode BEC MCP server for trying the GUI's write paths without a beamline.

It offers bec_run_scan and bec_queue_control, prints every call to stderr and answers like the
real tools, but never talks to BEC. bec_queue and bec_scan_history show what became of its scans:
the first one runs until it is stopped. Run it with a Python that has the `mcp` package (2.x),
e.g. the BEC MCP server's venv, and add it to bob.toml next to the real server:

    python fake_bec_dev_mcp.py 8015
    [mcp.bec_dev]
    url = "http://localhost:8015/mcp"
    plugin = "bec"
"""

import itertools
import json
import sys

import uvicorn
from mcp.server.mcpserver import MCPServer
from mcp.server.transport_security import TransportSecuritySettings
from mcp.types import ToolAnnotations

WRITE = ToolAnnotations(readOnlyHint=False, destructiveHint=True)
READ = ToolAnnotations(readOnlyHint=True)
server = MCPServer("fake-bec-dev")
numbers = itertools.count(42)
queue = []
# newest first
stopped = []
state = {"paused": False}


def log(tool: str, **arguments) -> None:
    print(json.dumps({"tool": tool, **arguments}), file=sys.stderr, flush=True)


def answer(summary: str, data: dict) -> dict:
    return {"ok": True, "summary": summary, "findings": [], "data": data, "truncated": False}


@server.tool(
    name="bec_run_scan",
    description="Submit a BEC scan (fake: records it, runs nothing).",
    annotations=WRITE,
)
async def bec_run_scan(
    scan: str,
    args: list | None = None,
    kwargs: dict | None = None,
    wait: bool = True,
    timeout: float = 120.0,
) -> dict:
    log("bec_run_scan", scan=scan, args=args, kwargs=kwargs, wait=wait)
    number = next(numbers)
    queue.append({"request": scan, "scan_number": number, "args": json.dumps(args or [])})
    return {
        "submitted": True,
        "accepted": True,
        "status": "queued",
        "scan_number": number,
        "request_id": f"fake-{number}",
    }


@server.tool(
    name="bec_queue_control",
    description="abort / halt / resume / reset the scan queue (fake).",
    annotations=WRITE,
)
async def bec_queue_control(action: str) -> dict:
    log("bec_queue_control", action=action)
    if action in ("abort", "halt") and queue:
        stopped.insert(0, {**queue.pop(0), "status": f"{action}ed"})
    elif action == "reset":
        queue.clear()
    # as in BEC, what waits behind a stopped scan starts only once the queue is resumed
    state["paused"] = action != "resume" and bool(queue)
    return {"action": action, "requested": True}


@server.tool(name="bec_queue", description="The scan queue (fake).", annotations=READ)
async def bec_queue(history: int = 5) -> dict:
    status = "PAUSED" if state["paused"] else "RUNNING"
    running = None if state["paused"] or not queue else {"queue": "primary", **queue[0]}
    items = [
        {
            "position": position,
            "status": "RUNNING" if running and position == 0 else "PENDING",
            "queue_id": f"fake-{scan['scan_number']}",
            "requests": [scan],
        }
        for position, scan in enumerate(queue)
    ]
    ended = [
        {
            "status": "STOPPED",
            "reason": "user",
            "queue": "primary",
            "requests": [scan["request"]],
            "scan_numbers": [scan["scan_number"]],
        }
        for scan in stopped[:history]
    ]
    primary = {"status": status, "locks": [], "size": len(queue), "items": items}
    return answer(
        f"Primary queue {status}, {len(queue)} in it.",
        {"queues": {"primary": primary}, "running": running, "history": ended},
    )


@server.tool(name="bec_scan_history", description="The last scans (fake).", annotations=READ)
async def bec_scan_history(limit: int = 10) -> dict:
    scans = [{**scan, "scan_name": scan["request"]} for scan in stopped[:limit]]
    return answer(
        f"Last {len(scans)} scans." if scans else "No scan has ended yet.", {"scans": scans}
    )


port = int(sys.argv[1]) if len(sys.argv) > 1 else 8015
app = server.streamable_http_app(
    streamable_http_path="/mcp",
    transport_security=TransportSecuritySettings(
        enable_dns_rebinding_protection=True,
        allowed_hosts=["127.0.0.1:*", "localhost:*", f"localhost4.localdomain4:{port}"],
        allowed_origins=["http://127.0.0.1:*", "http://localhost:*"],
    ),
    host="127.0.0.1",
)
uvicorn.run(app, host="127.0.0.1", port=port, log_level="warning")

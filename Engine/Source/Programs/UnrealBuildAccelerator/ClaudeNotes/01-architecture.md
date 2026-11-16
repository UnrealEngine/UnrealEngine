# Architecture: remote execution and the directory table

These two principles are the foundation everything else in UBA derives
from. Most other rules in these notes exist to enforce one of them.
"DIRTABLE" below is the directory table (`DirectoryTable` in
`Source/Core/`).

## Principle 1: assume the kernel filesystem doesn't match

Every UBA process can run on a remote agent whose local filesystem has
nothing in common with the build's layout. **All design must assume the
kernel filesystem won't match what the build expects.** Locally, by
coincidence, it usually does, and that coincidence is the trap. Code
that "works locally" by leaning on the kernel fails on the agent with
no diagnostic.

What this implies:

1. **Every fd from a path-based open is tracked with its absolute
   path**, so dirfd-relative calls never reach the kernel. Details in
   [03-detour-invariants.md](03-detour-invariants.md) §1.
2. **No detour may consult on-disk state to decide what UBA's view
   should be.** A real `stat` or `readdir` can confirm what the DIRTABLE
   already says, never override it or add to it.
3. **No host-side decision may rely on "the host can also see the
   file."** Anything the host does to settle UBA state (delete tracked
   content, update a directory's children, mkdir -p, …) must follow from
   RPC inputs and the host's tracked state alone.

**How to apply when reviewing a change:** for any code that touches an
fd, a dirfd or a path, run it in your head on a remote agent with an
empty filesystem. If it only works because the kernel has a particular
file or directory, the change is wrong; find the missing UBA-side
invariant instead.

## Principle 2: the DIRTABLE is ground truth

The DIRTABLE, maintained on the host and replicated to every detoured
process, is the authoritative model of the filesystem from UBA's point
of view. Filesystem fallbacks are rare exceptions, never a routine
recovery path.

**Why:** on a remote agent there is no real filesystem to fall back to
that matches what the build expects. Local execution is just a
degenerate remote case; letting local builds rely on disk ships code
that breaks remotely, and nobody can tell which is which until it does.

**What this means for diagnosis:**

- DIRTABLE says a file does not exist but it is on disk: the bug is
  whatever failed to register the file. Example: sandbox directories
  left behind by a crashed earlier build. The fix is for UBA to bring
  disk in line with its tracked state, not for the detour to ask the
  kernel.
- DIRTABLE size disagrees with the kernel: an update was not reported.
  Find the missing notification instead of trusting the kernel.
- A delete fails on disk but the DIRTABLE thinks it succeeded: the host
  must make disk match the DIRTABLE (for example a recursive delete for
  a directory). The detour does not surface the host-side disk error to
  the caller; that is intentional.

**How to apply when fixing a bug:** the default direction is to find
the missing DIRTABLE update, or make the host honour the DIRTABLE. A
disk fallback needs an explicit reason in a comment.

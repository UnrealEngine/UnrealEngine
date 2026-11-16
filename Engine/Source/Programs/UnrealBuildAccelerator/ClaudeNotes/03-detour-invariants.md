# Detour invariants

Rules for the detour code paths, `libUbaDetours.so` (LD_PRELOAD) and
`UbaStaticStub.bin` (static stub blob). Each one has cost a session when
violated. Read the code for how things work today; this note is about
why they must stay that way.

## 1. Every fd from a path-based open must be in `g_fileHandles`

**The rule:** every successful open, read or write, registers its fd in
`g_fileHandles` with its absolute (FixPath'd) path. There is no "this is
just a read, no need to track."

**Why:** dirfd-relative calls (`openat`, `unlinkat`, `fstatat`,
`getdents64`, `linkat`, …) are translated to absolute paths through
`g_fileHandles`. When the dirfd is missing, the kernel's idea of that
directory is used instead. Locally that is right by accident; on a
remote agent it is a different filesystem. The path must be absolute
because it travels to the host on close and back to other processes,
and a relative path would later resolve against the kernel's cwd, not
UBA's.

Example: Go's `os.RemoveAll` opens a directory, then deletes its
children through the dirfd. With the dirfd untracked, the whole cleanup
escaped UBA, the directory table drifted from disk, and a later `mkdir`
failed with `EEXIST`.

**How to apply:** route new open paths through the shared open code
instead of calling the kernel directly. `(NODETOUR)` on a dirfd-relative
call, or a `not in g_fileHandles` assert, is always a bug. The stub's
glibc `openat` hook still has this gap; do not copy it.

## 2. `libUbaDetours.so` crash handlers

The crash handlers report the callstack to the host. That is not
async-signal-safe, on purpose: the report is the whole point. What keeps
one crash from turning into two:

- **Eager binding (`-Wl,-z,now`).** Without it, the first call to each
  libc import inside the handler goes through ld.so's lazy binder and its
  internal lock. A signal that lands while another thread holds that lock
  deadlocks or crashes in the handler.
- **The nested-fault guard.** A second fault on the same thread
  (typically the unwinder on a corrupt stack) must exit at once instead
  of blocking on the lock the first report already holds.
- **No detoured I/O from the handler.** It would go through UBA's own
  RPC stream and desync it.

**Symptom when `-z now` is lost:** unrelated tools (rsync, sh, clang++)
die with SIGBUS at `libUbaDetours.so` PLT entries, the real crash hidden
behind the second one, and the host reports exit 9666. Check with
`readelf -d libUbaDetours.so | grep BIND_NOW`.

For more crash detail (core with the original signal, breadcrumb file),
see the env switches read by `AddExceptionHandler`.

**How to apply:** keep both safeguards, keep the handler minimal, and do
not add a second report path or retries. If the report can deadlock,
fix that.

## 3. Stub blob: nothing that emits a GOT load

**The rule:** code that ends up in `UbaStaticStub.bin` must not use
`__attribute__((weak))`, weak refs, or anything else that goes through
`.got`, `.got.plt`, `.dynamic` or per-variable TLS descriptors.

**Why:** `Build.sh` extracts only the folded `.text` section into the
blob. Everything else is left behind and reads as zero at runtime, with
no error. Example: a weak `__errno_location` compiled to
`cmpq $0, GOT_entry(%rip)`, which was always zero, so errno was never
set and every failing open in patched Go tools reported `errno=0`.

**How to apply:** use strong references to symbols defined in the blob,
or the `GlibcHandlerTable` import-slot pattern. After a stub change,
disassemble the function you touched (`llvm-objdump -d
--disassemble-symbols=<symbol>`) and check that no load targets an
address past the end of `.text`. Keep thread-locals in stub code small;
the stub provides its own small per-thread TLS.

## 4. The bridge's handled flag goes in R11

**The rule:** in `UbaStaticStub.S`, the value returned by the C handler
is kept in R11. Never R8 or R9, and do not save or restore R8/R9 around
the cleanup path.

**Why:** R8 and R9 are Go's `Syscall6` a5/a6 and the kernel reads them
on passthrough. An older revision parked the flag in R8, and `mmap` got
fd 0: `mmap(…, MAP_SHARED, 0, 0) = -1 ENODEV`, seen as `could not import
fmt (no such device)`. R11 is safe because `SYSCALL` clobbers it anyway.

**How to apply:** if you change the number of pushes in the bridge,
recount every `%rsp`-relative offset after it.

## 5. Posix file mappings

File-mapping handles carry their creator, and fds are fetched from the
creator over a unix socket (`UbaFileMapping.inl`). Rules the code alone
does not explain:

- Attach and close decide from the handle, never from env. A child's env
  can disagree with the creator's (a stale value in a container image).
- The id in a handle is never a raw fd number. A raw fd is reused after
  close and would serve the wrong file; a stale id fails cleanly.
- The Linux client side uses raw syscalls only, because it also runs in
  the static stub and under Wine.
- The fd server must survive transient `accept` errors. It is the
  session's only source of mapping fds; if it exits, every later
  detoured process fails to start (`NO MESSAGES RECEIVED BEFORE EXIT`).
- The fd server validates every request and never serves arbitrary fd
  numbers.
- A process that forks after the server started has no server thread
  in the child.
- Do not add a `pidfd_getfd` or named-shm fallback. `pidfd_getfd` needs
  ptrace rights that default container seccomp profiles block, and named
  shm brought back the cleanup problems this design removed.

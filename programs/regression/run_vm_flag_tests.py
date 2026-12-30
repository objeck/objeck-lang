#!/usr/bin/env python3
r"""VM command-line flag tests for obr.
 47. A poll of an accepted TLS connection does not make its handshake. An
    accepted connection handshakes in its first read or write; Select(false),
    which reads the session to see what a read would return, did it instead,
    and so sent the server's flight from inside a poll, in a send that waits
    when the client is not reading. tls_select_before_handshake.obs accepts a
    connection and polls it twenty times while this script, the client, has
    sent a ClientHello and reads nothing; afterwards the client must find
    that the server sent it nothing (it used to find the server's flight), and
    no poll may have taken half a second.

Usage: python run_vm_flag_tests.py <bin_dir>

<bin_dir> must contain obc(.exe) and obr(.exe). Three things are asserted:

 1. Interpreter/JIT equivalence -- vm_jit_equiv.obs prints the same bytes under
    --jit=off, the default, and --jit=1 (compile everything on first call).
    The output is checked to be non-trivial first: an empty-vs-empty comparison
    would pass on a program that failed to run at all.
 2. Values are validated -- --objeck-stdio=1, --jit=banana and
    --gc-threshold=2x each exit non-zero with a message naming what was
    expected. Every one of these used to be silently accepted. So are values
    too large for their type, which used to wrap: --jit=4294967297 ran as
    --jit=1 on Windows, and --gc-threshold=18446744073709551617 as 1 byte.
 3. The usage text states valid values for every flag, and is the same on
    every platform (it is generated from one string now).
 4. --lib-path actually reaches the VM's native-library loader. The fixture
    calls Cipher.Hash->SHA256, which lives in libobjk_crypto under
    <lib>/native/. A COPY of obr (with the runtime DLLs it needs on Windows)
    runs from a scratch directory that has no lib beside it, with
    OBJECK_LIB_PATH removed: it must FAIL with nothing pointing at the
    libraries, and pass when the flag (or the variable) does. Two earlier
    versions of this check proved nothing: one used a fixture that loaded no
    native library, the next ran the deployed obr from another cwd -- but
    Windows resolves the ..\lib\native fallback against obr.exe's OWN
    directory first, so the deployed binary finds its libraries from anywhere.
 5. An unsupported locale does not stop the program. Python 3 puts
    LC_CTYPE=C.UTF-8 in every child's environment when LANG is unset (PEP 538),
    so this script hands obr exactly that from any shell with no LANG; macOS's C
    library reports it as the composite "C/C.UTF-8/C/C/C/C", which libc++ cannot
    turn into a std::locale, and obr used to exit with a collate_byname message
    before the program ran -- seven failures above that were not the VM's. A
    locale the system does not have (LANG=xx_YY.bogus) is the other shape. Both
    must run the program, print what the default run printed, and still write
    wide characters as UTF-8 (the byte check is POSIX-only: the Windows console
    path reads no locale variable).
 6. A locale the program asks for and the system lacks does not stop the
    program. Runtime->SetLocale("xx_YY.bogus") made the VM build a std::locale
    from the NULL that setlocale returned, and the constructor's exception
    ended the program. With the JIT on, the old VM aborted, which the
    regression runner sees; interpreted, it printed ">>> virtual machine:
    internal error: locale constructed with null <<<" and POSIX obr still
    exited 0, and the runner never runs a program with --jit=off. The VM
    refuses the name now; vm_set_locale_refused.obs must reach its last line
    with no internal error on stderr, interpreted and with every method compiled.
 7. A program that dies inside the VM exits non-zero. Execute prints
    ">>> virtual machine: internal error: ... <<<" and returns -1 when an
    exception escapes the interpreter, and the POSIX entry point returned 0
    regardless, so on Linux and macOS such a program reported success to
    whatever ran it. vm_error_exit.obs reaches that catch through
    Runtime->SetProperty("runtime.test.throw", ...), a key the VM reserves to
    throw on purpose; it must print the line and leave obr non-zero both by
    default and with --jit=1, where the JIT's bridge reports it the same way
    (since #778). vm_thread_error_exit.obs throws the same way from a spawned
    thread's Run, which had no catch and aborted (std::terminate): it must
    print the line and exit non-zero by status, under --jit=off, by default
    and with --jit=1. And a command line that is all flags ("obr --jit=off")
    names no program: that is the usage and a non-zero exit, not a silent
    one (it was a silent exit 0 on POSIX).
 10. The nursery knob and the GC statistics. --nursery (and OBJECK_NURSERY)
    accepts 256k and 64m, refuses 2x and 0 with a message naming the range,
    and the flag wins over a bad variable. gc_nursery_knob.obs runs more minor
    collections with a 256k nursery than with the default -- it reports its
    counters on stderr, since a collection count is not stable enough for the
    differential to compare across -opt levels, so they are read from there and
    its stdout stays the bare PASS line; OBJECK_GC_STATS=1
    prints a summary line with every field; runtime.memory.peak is never below
    runtime.memory.used (the fixture checks that itself). And collection stays
    correct when minor GCs are frequent: obj_size_layout, minor_gc_stress,
    core_thread_gc_stress, gc_minor_closure_capture, gc_zero_field_nursery_end,
    gc_closure_capture_nursery_end and opt_inline_and_or_slots pass with
    --nursery=128k and 256k, interpreted and with every method compiled. (At those sizes an integration-1
    obr lost a zero-field object that was the last allocation before a
    collection, and a closure capture copied just before one.) A v2026.9.4 obr
    fails all of this: it does not know the flag. gc_mt_small_nursery_stress
    then runs 100 times with --nursery=256k, interpreted and with every method
    compiled, on two CPUs where taskset exists: threads finish while others
    force collections, and a collection that landed after a thread's entry
    method returned crashed a mark thread on its null current frame (SIGSEGV
    with no output).
 8. An exception in a call the JIT's bridge made ends the program, not the
    process. Neither backend registers unwind information for the code it
    emits, so a C++ exception thrown under compiled code used to terminate
    obr (SIGABRT) before Execute's catch printed anything; the bridge catches
    it now and reports it as Execute would: the internal-error line, the
    stack, exit status 1. jit_bridge_exception.obs reaches it with
    Runtime->SetProperty("runtime.test.throw", ...) from a native method
    (compiled in every mode), by default through the interpreter the bridge
    nests and under --jit=1 through the bridge's trap callback. The regression
    runner cannot tell the
    abort from the error (an expected runtime error is any non-zero exit with
    output), so the status is named here.
 9. A zero divisor reads the same interpreted and compiled. The interpreter
    printed ">>> Divide by zero <<<" and compiled code ">>> Divide by zero in
    native JIT code <<<" (S4); both print the first now (the text lives in
    core/shared/int_ops.h). bad_runtime_divzero.obs must print exactly that
    line and exit non-zero under --jit=off, the default and --jit=1. The
    regression runner accepts any non-zero exit with output, so it cannot
    see the text.
 11. The heap verifier. OBJECK_GC_VERIFY=1 checks the collector's invariants
    at every collection (core/vm/arch/memory_verify.cpp): the GC stress tests
    and four collection tests pass with the same output with it on, and each
    OBJECK_GC_VERIFY_INJECT fault (field, barrier, mark, terminator) in
    vm_gc_verify_inject.obs stops obr with the verifier's report -- a verifier
    nothing can trip would pass the first half just as well as a correct heap.
 12. Stack-trace method names read like the source. vm_trace_fn_param_format.obs
    faults inside a method with scalar, array, object and function-typed (single,
    nested, doubly nested, function-returning) parameters; the names on its
    unwinding lines must match exactly at -opt s0 and s3 under --jit=off, the
    default and --jit=1. MethodFormatter used to print a function-typed parameter
    as '(a:Int, , , b:Int, ...)~Int' and a mid-list Float[] as 'Float[,]'.
 14. Non-ASCII names end to end. Copies of obc and obr, a library directory
    and the sources sit under a directory named with Latin accents, CJK and a
    character outside the BMP. obc compiles a source there (the argument, the
    library path from OBJECK_LIB_PATH, the libraries it lists and reads, the
    .obe it writes); obr runs the result and loads a native library from that
    library directory, by OBJECK_LIB_PATH and by --lib-path; the program gets a
    non-ASCII argument, reads a non-ASCII variable this script set, sets one a
    child process checks (directly and through CommandOutput's variables), and
    runs CommandOutput with the temp directory on a path with a space. On
    Windows the tools took the CRT's ANSI argv, read the environment through
    getenv_s, loaded libraries with LoadLibraryA and opened files with narrow
    names, so all of it failed there; on Linux and macOS the program's
    arguments were widened byte by byte.
 15. The other tools take non-ASCII names too, each where <bin_dir> has it.
    obu verifies the committed signed fixture (tools/cicd/fixtures/obu_verify)
    from a copy of itself under the non-ASCII directory, given the archive and
    manifest by non-ASCII paths. obb packages a program from a non-ASCII .obe
    and toolchain directory (by -tool_dir and by OBJECK_LIB_PATH) into a
    non-ASCII target and application name, and the packaged launcher (obn,
    from <lib>/native/misc) runs it from another directory, handing it a
    non-ASCII argument, an argument with a space and the environment. On
    Windows all four used the CRT's ANSI argv (and obn its ANSI envp, with no
    quoting for _spawnve), so each failed there.
 16. Non-ASCII text reaches a pipe and a console intact. obd, debugging a
    program under the non-ASCII directory with its output piped, prints the
    binary's path, a source line and the program's output as UTF-8 (in the
    default narrow mode on Windows the first non-ASCII character left wcout
    failed, and the session printed nothing more; the listing wrote UTF-8
    through narrow cout). It also stops at a breakpoint set in a non-ASCII
    source file name: its command scanner knew only ASCII letters, so
    'b debogue_é.obs:4' was an unknown token on every platform. On Windows,
    with the console on code page 437, obu's
    messages and obd's banner read back from the screen as written (obu wrote
    UTF-8 bytes, which the console decoded as code page 437). The console half
    reads the screen buffer of a console it creates, so it needs a session
    that can create one; it reports a skip when it cannot. It reads the
    screen cell by cell and rejoins the lines the console wrapped: a
    double-width character that does not fit at the end of a row moves to
    the next row and leaves a blank cell behind, where the path's length and
    the console's width put it, so read as plain rows the same path held a
    space on the windows-arm64 runner (a 120-cell console) and not on
    windows-x64 (110 cells, the same temp directory).

 17. The call depth. --call-depth (and OBJECK_CALL_DEPTH) sets how deep calls
    may nest, from 256 to 1048576 (default 16384); 255, 1048577, 0 and 'deep'
    are refused with a message naming the range, and the flag wins over a bad
    variable. With --call-depth=300, vm_call_depth_limit.obs recursing 290
    frames deep prints "reached 290 of 300" and 310 frames ends with exactly
    ">>> call stack bounds have been exceeded! <<<" and exit status 1 -- not a
    signal -- under --jit=off, the default and --jit=1. The default maximum
    holds 10,000 frames on a spawned thread in all three modes, and 16,000
    interpreted (a POSIX thread's 8 MB native stack ends compiled recursion
    near 12,000 small frames, with the same error), and ends a runaway
    (20,000) with the same line and status 1; the listing names the innermost
    and outermost frames and counts the rest rather than printing 20,000
    lines. --call-depth=100000 lets a spawned thread recurse 60,000 frames,
    compiled or not: its native stack is sized for the larger maximum. And
    the collector works through a deep stack: with --nursery=256k and the
    heap verifier on, 10,000 frames each hold an object across dozens of
    minor collections and every object is intact afterwards, in all three
    modes. A
    v2026.10.1 obr fails all of this: its call stack was a fixed 256 frames,
    and it does not know the flag.
 17. A heap threshold given with --gc-threshold scales with the live heap.
    It holds as given while a major collection leaves a quarter of it free, and
    follows the live heap (twice what survived) while it does not. Held fixed
    whatever survived, a threshold below the live heap collected on every
    allocation: gc_fixed_threshold_scales.obs, keeping 4,000 objects under
    --gc-threshold=64k, ran 23,539 majors (11-18 s) and runs 8 now. It and
    gc_heap_sizing.obs pass under --gc-threshold=64k and 1m, interpreted, by
    default and with every method compiled; the regression runner passes no VM
    flags, so under it the fixture checks only its data.
 18. A native library's call back into Objeck is bounded. No library in the
    repository calls back, so this builds one with the platform's C++
    compiler (native_callback/callback_lib.cpp; skipped where there is none)
    whose function calls an Objeck method that calls it again. Through it
    (native_callback/vm_native_callback_depth.obs), a 300-deep recursion runs;
    runaways in try blocks recover with "call stack bounds have been exceeded",
    twice, on the main thread and a spawned one; and an unguarded runaway ends
    with exactly the call-stack line and exit status 1 -- under --jit=off, the
    default and --jit=1. Each call back used to get a call stack of its own, so
    nothing bounded the recursion and it died in the OS (0xC00000FD, SIGSEGV)
    with no output. The same library also reads the VMContext it is handed:
    APITools_GetAbiVersion must report 1 and struct_size must cover every
    field lib_api.h declares ("abi 2 1").
 19. Transparent huge pages stay off the stacks of the threads the VM starts
    (Linux only). While vm_thread_stack_pages.obs holds 100 idle threads, every
    thread's 8 MB native stack carries the kernel's no-huge-page flag ("nh" in
    /proc/<pid>/smaps) and holds no huge page, under --jit=off, the default and
    --jit=1. glibc allocated those stacks, and where THP is on for every mapping
    the kernel backed each with a 2 MB page at its first touch: in WSL, 100
    idle threads held 37 MB more (30 MB of it AnonHugePages), 130 MB more with
    --call-depth=100000. The check reads flags, not sizes, so it holds whatever
    the host's THP setting is.
 20. A method holding a Float or function-reference conditional is compiled.
    The compiler passed every conditional's value through an Int store, so the
    JIT gave up on any method with a Float one ("compile failed" under
    OBJECK_JIT_REPORT=1) and it ran interpreted, about 40 times slower in a
    loop, with every answer right -- which only the report can see. With
    OBJECK_JIT_REPORT=1 and --jit=1, jit_conditional_value_types.obs passes and
    its Float conditional methods (SumTernary, Pick, Fill) and function-reference
    ones (ChooseFunc, ApplyChosen) report "compiled".
 21. Float->NaN(), Float->Inf() and Float->NegInf() are compiled. Their opcodes
    (NAN_FLOAT, INF_FLOAT, NEG_INF_FLOAT) were unknown to both JIT backends, so
    one `best := Float->Inf()` left the whole method to the interpreter
    ("unsupported opcode 33") -- every kNN, clustering and min/max loop in
    System.ML and System.AI. With OBJECK_JIT_REPORT=1 and --jit=1,
    jit_float_limits.obs passes, every one of its methods reports "compiled",
    and its stdout, which carries the raw bits of every result, is byte for byte
    what --jit=off prints.
 22. Multi-dimensional array accesses give their index registers back. ArrayIndex
    leaked the register of every later index already in a register (a computed
    index, a cached local, a pinned loop local's copy), so a method with several
    2-D accesses in loops ran the pool dry and was left to the interpreter
    ("compile failed"). With OBJECK_JIT_REPORT=1 and --jit=1,
    jit_array_index_registers.obs passes, its Mahalanobis, Adam and Cube
    methods report "compiled", no method in it reports its register pool out
    of balance, and its stdout (the raw bits of every result) is byte for byte
    what --jit=off prints.
 23. --jit=off and OBJECK_JIT_DISABLE=1 run the interpreter only. A method
    declared `native` (every library method so declared, too) was compiled on
    its first call whatever the setting, so "off" still ran compiled code and
    the nightly differential's s0/off configuration was not an interpreter run.
    With OBJECK_JIT_REPORT=1, jit_off_interprets_native.obs reports no compiled
    method under --jit=off or OBJECK_JIT_DISABLE=1, reports its native Sum and
    Scale compiled with the JIT on, and prints the same stdout all three ways.
 24. The operand-stack reference maps agree with the live stacks
    (OBJECK_GC_ROOTS=audit, docs/GC_ROOTS_DESIGN.md phase 1). The collector
    still marks and relocates every stack word on a guess; the audit computes
    at every collection what the maps say each word is, without changing what
    is marked. Interpreted, with a 256k nursery for frequent collections, on
    fixtures for the and/or slot (gc_cond_value_root, opt_inline_and_or_slots),
    func-ref parameters (closure_nested_capture) and the collections library
    (collect_hash_open): every map builds, every thread's frames account for
    every word on its stack, no word typed as a reference points at nothing,
    and no word typed Int or Float points at an object. get_class_height_test
    has a thread inside Base->GetClass() while another collects: the map of
    GetClass was one word too high after its trap (the one TRAP_RTRN that
    pushes nothing), and a thread parked there was mismatched.
 25. A minor collection leaves an Int alone, whatever its value (#1452). The
    collector relocated every operand-stack word equal to a moved object's old
    address, so an Int holding GetInstanceID() changed under a collection. It now
    skips the words the reference maps type Int or Float (GC_ROOTS_DESIGN.md
    phase 2). gc_int_not_relocated.obs keeps an ID pending across 2,000
    allocating calls and, with --nursery=64k, passes interpreted at -opt s0 and
    s3. Since instance IDs became counters rather than addresses, Objeck code
    can no longer produce an Int equal to an object's address, so this check
    has no trigger left: it guards against a regression in how IDs are kept,
    and it does not show that the reference maps type the stack correctly. The
    negative control that ran the old guess (OBJECK_GC_ROOTS=conservative) and
    expected a failure is gone for the same reason; section 28 restores both
    with a test-only hook (#1473).
 26. A compiled frame's spill slots are roots only while they hold a pending
    value. On AMD64 the entry zeroing was one slot short and left TMP_REG_0
    holding what an earlier method at the same frame pointer had spilled, and
    a slot was never cleared after its reload, so a dead 32 MB array outlived
    every collection. vm_flag_fixtures/jit_stale_spill_slot.obs passes with
    --jit=1 and --jit=off at -opt s0 (the entry-zeroing path) and at -opt s3,
    where the compiler inlines the spilling method into a frame that stays
    live and the reference slot must be cleared on reload (GC roots phases 3
    and 4, docs/GC_ROOTS_DESIGN.md: AMD64 and ARM64). The fixture is outside
    the regression runner's directory because the runner passes no VM flags.
 27. The reference maps type the stack right when compiled code calls back into
    the interpreter (#1475, #1476). A compiled method entered from the
    interpreter is not in the call stack, and the frames a nested interpreter
    runs for it were laid directly over its caller's words, so its own pending
    words were typed by the callee's map: a live reference typed Int was neither
    marked nor relocated, and the nightly heap verifier found typed references
    into the nursery (query_index_differential, query_expr_differential, JIT
    on). Section 24 runs interpreted, so it never saw this. gc_roots_jit_bridge.obs
    runs with the JIT on, its interpreted callee kept interpreted
    (OBJECK_JIT_THRESHOLD), a 64k nursery and the roots audit, at -opt s0 and s3:
    the same four counts as section 24 must be zero. Before the fix the audit
    found hundreds of shifted words at s0 and of over-long frames at s3.
 28. A collection leaves an Int alone when its value IS an object's address
    (#1473). Runtime->TestAddressOf(o) returns an object's address as an Int,
    and 0 unless OBJECK_GC_TEST_HOOKS=1, so ordinary programs cannot reach it.
    vm_flag_fixtures/gc_address_int_pending.obs keeps such an Int pending across
    200 allocations at --nursery=64k. Interpreted it must PASS, and
    OBJECK_GC_ROOTS=conservative (the old guess) must make it FAIL: the negative
    control section 25 lost when instance IDs became counters. Without the
    variable the fixture refuses to run, so a missing hook cannot pass. With the
    JIT on (--jit=1) it must PASS too: a compiled frame spills a pending value the
    reference map proves an Int to a TMP_VAL_* slot the collector never reads
    (GC roots phases 3 and 4: AMD64 and ARM64), and OBJECK_GC_ROOTS=conservative,
    which scans the old window over every slot, must make the compiled run FAIL
    as well, so the typed slots are shown to be what keeps the Int intact.
 29. A fatal compiler error leaves through the command line's own door. The
    compiler's back end ended the process with exit(1) where it could not go
    on, which also killed any host that embedded it (the language server, the
    REPL); it throws CompilerFatal now and obc prints the same text and exits
    with the same status. A library that is not there ('-lib no_such_library')
    must print "Unable to read library: ..." and exit 1 with no "internal
    error" and no .obe, and an executable named as a library must print
    "Unable to use executable ..." and exit 1. The embedding half is
    tools/lsp/tests/run_lsp_tests.py (check_fatal_library).
 30. The loader refuses a malformed program with a message and status 1, never
    a crash. The inputs are what the loader fuzz target (tools/fuzz/loader)
    found, reduced, in vm_flag_fixtures/loader/ as decompressed images; the
    check stamps each with this toolchain's version and compresses it as obc
    does, so the version check cannot refuse it first. A control repacks a
    freshly compiled program the same way and must run, and .obe files shorter
    than the size header must be refused rather than read past their end.
    Then the verification pass (Loader::Verify): the control program with one
    operand changed per rule -- a jump out of its method, a local beyond its
    frame, a call to a class or method that does not exist, an unknown trap
    id, a method that runs off its end, an unknown declaration type, a start
    method that does not exist -- each refused with the rule's message.
 34. The loader refuses a program whose code was changed after it was compiled,
    in every JIT mode, where it used to load it and crash. The rules relate what
    made each value to what it is used as (Loader::Verify, arch/ref_map.h): a
    number read through as a reference, a float used as an integer, an object
    used as an array, class memory in place of an instance, a return at the
    wrong stack height, a literal copied from outside its constant table or
    into too small an array, a method that does not begin by storing its
    parameters or whose parameter count is not its signature's, a call on a new
    object of another class, an instance variable beyond the object's class, and
    the class rules (CLASS_RULES, arch/ref_map.h: on since 2026-11-27): a method
    called on its caller's own instance where the method belongs to an unrelated
    class, two object parameters of unrelated classes stored to each other's
    local, an Int field read as a Float.
    vm_flag_fixtures/loader_verify_control.obs is compiled at -opt s0 and s3;
    each case changes one thing in it (found by pattern, not by position) and
    must be refused with its rule's message and status 1 with the default JIT,
    --jit=off and --jit=1. The unchanged program must run in all three, and
    with OBJECK_VERIFY_ONLY=1 must load, print nothing and exit 0. A virtual
    call whose override was renamed away stops with "Invalid virtual call"
    instead of running the declaration's empty body. And a valid program that
    clears a Nil array (vm_flag_fixtures/nil_array_clear.obs) gets the Nil
    runtime error in all three modes, where it crashed the VM. The limit on a
    method's operand stack (1,000 words above its arguments) is met where it is
    passed: a function given 400,000 pushes is refused at the 1,001st word, where
    the walk used to keep a state for every one of them first (gigabytes) and
    compare afterwards; 1,000 words load and run.
 41. A library method whose body is a trap does not crash the VM when a valid
    program gives it Nil. Such a method is not virtual, so the call never looks
    at the receiver, and 30 handlers read through a Nil one: 'select' on a Nil
    String, Serializer->Write, Deserializer->Read*, Timer->Start and End,
    FileReader->ReadByte, TCPSecureSocket->Close, DllProxy->Unload and
    CallFunction each ended the VM with a segmentation fault in every JIT mode.
    Three functions did the same for a Nil argument (File->GetFullName,
    TCPSocket->Resolve, Runtime->CommandOutput). vm_flag_fixtures/
    nil_trap_receiver.obs makes eleven of the receiver calls with nothing
    guarding them: each must end with status 1 and the Nil runtime error, in
    all three modes, and the three functions must return Nil. Then
    check_nil_trap_probe.py reads lang.obs and calls EVERY public trap-bodied
    method on a Nil receiver, and with each reference argument Nil, in all three
    modes: none may end by a signal or hang. (Recovery under ?-> and try is
    nil_trap_receiver_recovery.obs, in the regression suite.)
 31. A collection leaves an Int[] element alone when its value IS an object's
    address (GC roots phase 6, docs/GC_ROOTS_DESIGN.md section 10). An Int[]
    and an object array shared one heap tag, so the collector scanned every
    Int[] element as a possible reference and relocated one equal to a moved
    object's address, interpreted and compiled, in default mode. The compiler
    now allocates an Int[] with NEW_INT_ARY (INT_ARY_TYPE, never scanned) and
    an object array with NEW_OBJ_ARY. vm_flag_fixtures/gc_address_int_array.obs
    keeps such an address in an Int[] element across 200 allocations at
    --nursery=64k: it must PASS with --jit=off and --jit=1 at -opt s0 and s3,
    and OBJECK_GC_ROOTS=conservative, under which the collector scans an Int[]
    the old way, must make every one of those runs FAIL, so the heap tag is
    shown to be what keeps the element intact.
 32. A call whose arguments already fill most of the register pool still compiles.
    Handing a trap its arguments took three registers beside them to find the
    operand stack's top, and reading its result back took two, so an array
    literal of five to eight strings (every element held in a register until the
    array is built) ran the pool dry at the trap: "compile failed ... no free
    integer register", the whole method left to the interpreter, the most
    common such reason in the regression suite. One register does each now.
    With OBJECK_JIT_REPORT=1 and --jit=1, jit_trap_register_pressure.obs passes,
    its five- and six-string literal methods and its mixed-argument method
    report "compiled" (AMD64; the ARM64 JIT is a separate file), and its stdout
    is byte for byte what --jit=off prints.
 33. A native library may declare the ABI it was built against by exporting
    objk_lib_abi (lib_api.h, OBJK_DECLARE_LIB_ABI). The VM checks it right after
    the library loads, before load_lib: a library that needs a newer VMContext
    than the VM provides, or comes from another toolchain version (VER_NUM), is
    refused with a non-zero exit and a message naming the library and both
    sides' versions; a matching one loads, and so does a library with no export
    (every library shipped today). native_callback/callback_lib.cpp is built four
    ways for this (no export, matching, newer ABI, other toolchain) and
    vm_native_abi.obs loads each.
 34. An exception that leaves the MAIN thread's interpreter while other threads
    run ends the program by its status, never by a crash. Execute's catch used
    to return at once, past the code that stops the program's threads when Main
    returns: the loader freed the program under four interpreting workers and
    8 runs in 300 of vm_error_exit_with_threads.obs under --jit=off ended with
    an access violation on Windows x64. The failed run now takes the same way
    out as a normal return (halt, wait, free the program only when the threads
    have gone; with one still live, end the process without teardown). The
    fixture runs 100 times under --jit=off and 25 by default and under --jit=1:
    each run prints the internal-error line and exits with the plain failure
    status.
 35. A memory limit that stops the VM from reserving the main thread's call and
    operand stacks is an out-of-memory report, not an abort (POSIX only: an
    address-space limit set with RLIMIT_AS; skipped with a line on macOS, where
    the limit cannot be lowered, on Windows, and wherever a probe child cannot
    be started under one). The reservation is made before the
    program runs; it is now under Execute's own handler, where it used to leave
    Execute and reach the entry point's backstop. Under limits from 96 MB to
    1.5 GB with --call-depth at its maximum, every run either runs the program
    or prints a line of the VM's own (out of memory, or the collector's when
    the limit is below the nursery) and exits 1: no signal, no "terminate
    called".
 36. A function called through a function value is compiled on its own call
    count, whatever else was called through the same call site. A dynamic
    call's operands are the words its arguments take and its return type, not
    a method, yet the interpreter kept JIT state on the instruction: a callee
    the JIT refused marked the site, and compiling any method whose class id
    and method id equalled the site's operands rewrote it; either way every
    other function called there was compiled on its FIRST call. With
    OBJECK_JIT_REPORT=1 and the default threshold,
    jit_dynamic_call_threshold.obs reports Often (24 calls) compiled and Once
    (one call, after a refused callee) not; and in a generated program with a
    1010-method class -- method id 1003 is the return-type code of an Int, so
    for the site whose argument words equal that class's id the two pairs
    coincide -- none of 48 functions called once each through sites of 1 to 48
    argument words is compiled, while the class's own methods are.
 37. A class's table of resolved virtual calls takes memory in proportion to
    its entries. Every insert used to copy the whole table and keep the copy it
    replaced, for readers that might still hold it, until the class was
    destroyed: N declarations resolved for one receiver class held N(N+1)/2
    entries. A generated program whose one concrete class overrides 6,000
    virtual declarations and calls each of them twice through the base type
    peaked at 1,073 MB (23 MB without the calls); its peak resident size
    ([gc-stats] peak_rss_bytes) must now be within 32 MB of the same program
    making no call, with the JIT at its default and off.
 38. The thread-fault registry holds nothing for a thread that can no longer
    be joined. OBJECK_THREAD_FAULT_STATS=1 (a test hook) makes the VM print
    what the registry holds when Main returns: "[thread-faults] records=N
    handles=M". A Thread object started again while its earlier run was still
    going made that run unjoinable, and when it then faulted its message was
    stored under a key no Join could ask for, one for good per repetition:
    thread_fault_registry.obs "abandoned" 200 times left records=200. It must
    leave records=0, and thread_restart_join.obs (a restart while a Join of the
    earlier run is parked, and a restart whose earlier run then faults) must
    leave records=0 handles=0 in each JIT mode. A thread that returned normally
    and was never joined kept its handle's binding, with isolation on or off
    ("unjoined" and "plain" 2000 times left handles=2000): both must leave
    handles=0, and 4,000 such threads must cost under 32 KB of peak resident
    memory each over 500 (9 to 13 KB on Linux x64, all of it the unjoined
    thread's own stack, which this does not change: the bound is a ceiling,
    the registry line is the measurement). Faulted threads that are never
    joined are the one open-ended case, and are capped: "capped" 10000 times
    (ten thousand faulting, unjoined threads) must leave records=4095
    handles=4095 dropped=5904 -- the newest 4096 kept, less the newest one
    that the program joins -- must print the one-line count of dropped faults,
    and its three Joins must report the newest worker's own message, "Thread
    fault record dropped" for the oldest, and nothing for a worker that did
    not fault; "capped" 100 times, under the cap, drops nothing. The hook's
    line also carries peak=N, the most records that were ever waiting for a
    Join at once, counted from the entries themselves after every fault: it
    must be exactly 4096 for "capped" 10000 and for thread_fault_join_many.obs
    (4300 faulted workers joined after they have all ended), never more.
 39. A caller and its callee compiled at the same moment by two threads give
    the right code. A generated program has 24 pairs: a long `Caller`, compiled
    on its first call, that holds a call of a `native` `Leaf` its first call
    does not take. The main thread announces each caller and calls it; a
    second thread waits for the announcement and calls the leaf, so the leaf's
    compile patches the caller's call site while the caller's backend is still
    reading the caller's opcodes. The values must be right in each JIT mode.
    Under a ThreadSanitizer build of obr (docs/design/JIT_CALL_SITE_PATCHING.md
    says how to make one) this section also fails on any data race report
    between PatchCallSites and a compiling backend: there was one per pair,
    24 in every run, until a compile held the call-site lock shared.
 40. A dynamic call site is never written to. Two threads call functions the
    JIT refuses through one site (jit_dynamic_call_shared_site.obs); the
    auto-JIT's "refused" mark used to be stored into the shared instruction
    by both. Under OBJECK_JIT_PATCH_VERIFY=1, which now stops the VM when it
    finds a dynamic call with a non-zero third operand, the program must pass
    at the default threshold and with --jit=1, and its compilable function
    must still be reported compiled after the refused ones went through the
    site.
 41. A direct call site's "refused" mark is stored by one thread at a time.
    Four threads reach each of 48 direct call sites together while the JIT
    refuses the callee (jit_refused_site_threads.obs): each found the site
    unmarked and each stored the mark into the same word with no lock. The
    values must be right, with OBJECK_JIT_PATCH_VERIFY=1, at the default
    threshold, with --jit=1 and with --jit=off, and the JIT must report the
    48 callees refused. Under a ThreadSanitizer build of obr this section
    also fails on any data race report whose two accesses are both writes of
    a call site's mark (StackInstr::SetOperand3 in both stacks). Before the
    mark was stored under the call-site lock the tool reported one in each of
    three runs (with --jit=1 every time, at the default threshold in one of
    the three; it reports a pair of code locations once, not once a site);
    after, none in three runs.
 42. A Thread object started again without a Join does not keep its earlier
    run's native thread. thread_restart_unjoined.obs starts one worker
    object 300 times, each time after the run before it has ended, and joins
    only the last run. Each restart overwrote the earlier thread's handle,
    which nothing then closed or joined: 300 restarts left 598 more memory
    mappings on Linux (the threads' stacks; the program counts them itself)
    and 300 open handles on Windows. With OBJECK_THREAD_FAULT_STATS=1 the
    VM's line must read restarted=306 reclaimed=306 in each JIT mode (the 300
    and the program's 8 warm-up runs, less the first run of each), and, on a
    second run of 2000, restarted=2006 reclaimed=2006. The counts say what
    the VM believes it gave back, so on Linux the mappings are counted too,
    from the program's own line ("mappings: B before, A after N restarts"):
    a run must leave fewer than one more for two restarts (none, on the
    plain VM; a ThreadSanitizer build maps some of its own). A build for a libc other
    than glibc counted every replaced thread as reclaimed while its stack, the
    VM's own mapping, stayed: the counts read 2006 and 2006 and the mappings
    grew by 4012 (measured on glibc with the detach path forced). Such a build
    now leaves the stacks to the libc (make EXTRA_FLAGS=-DOBJECK_LIBC_THREAD_STACKS
    forces that path on glibc: growth 0 to a few, the libc's cache of stacks).
 43. A stream closed while a line read on it is finishing leaves no mark for
    the next stream that gets its number. line_feed_mark_after_close.obs has
    a reader finish a line that ends in a bare CR while the main thread
    closes the stream and opens another whose peer sends LF, X. The reader
    is put in the gap by a handshake, not by a delay: with
    OBJECK_NATIVE_TEST_DIR and OBJECK_NATIVE_TEST_PAUSE=line-end-before-mark
    the VM writes line-end-before-mark.reached, with the stream's handle, when
    the reader has found nothing after its CR, and holds it there until the
    program, having closed the first stream and opened the second, creates
    line-end-before-mark.release. The second stream's first byte must be its
    LF, over TCP and over a pipe, in each JIT mode; the reader must have been
    held; and the second stream must have been opened with the handle the
    reader held (the VM notes each open in notes.log), so the number really
    was reused. Which number the system hands out is its own choice (always
    the closed one on POSIX, usually on Windows), so the run is repeated, up
    to 50 times, until it does. If it never does, the checks that need it
    are UNCOVERED: a line each, and the count in the script's last lines
    ("Uncovered: N", which verify_platform puts in its summary), and on POSIX
    a must-fail run that could not be made is a failure. A run with the fix
    left out that ends before its reader reports is a failure, not a missing
    reuse. The search is itself checked on made-up runs. The same run with OBJECK_NATIVE_TEST_FAULT=line-end-mark-
    unchecked, which makes the mark by the number alone as it used to be made,
    must fail with the second stream reading X (88) first.
 44. Select(false) on a TLS socket answers for the session, not for bytes on
    the socket. The peer is a TLS 1.2 server in this script (ssl.MemoryBIO)
    that decides what goes on the wire; tls_select_records.obs is the client.
    After a line that ends at a bare CR: a close_notify with the TCP connection
    left open must make Select answer 1 and the read return 0 at once (Select
    took the alert and then answered 0 for good); an LF record followed by
    the first five bytes of the next record must leave Select at 0 until the
    rest arrives (it answered 1 for the partial record, and the read waited);
    and a byte that is not an LF, which Select has to read to know, must be
    given back and read.
 45. The polls of socket_line_cr_select.obs are polls of a socket the LF has
    reached: with OBJECK_NATIVE_TEST_FAULT=select-socket-only (Select asking
    the socket alone, as it did) all ten answer 1 and the program fails. Its
    stdout is the same on two runs.
 46. A read made while a poll is held after it has seen the line-end mark
    loses no byte. socket_select_reader_race.obs with
    OBJECK_NATIVE_TEST_PAUSE=tcp-select-marked and the handshake directory:
    with LF, X, LF, Y waiting the read returns X, the poll, let go, answers 1,
    and the next reads return LF and Y (the poll used to take the second LF,
    and the read returned Y); with LF, X waiting the poll answers 0 and
    returns at once.
 47. Close() of a UDP client that is moving to its next address ends every
    call in flight (Linux, macOS). udp_fallback_close.obs: a two-address
    client of a server on 127.0.0.1 alone; one thread's write finds ::1
    refused and moves on, another thread reads, and the main thread closes
    the client. OBJECK_NATIVE_TEST_FAULT makes the move take the path where a
    fresh socket replaces the old one under its descriptor (what macOS needs
    for an IPv4 peer after an IPv6 one); OBJECK_NATIVE_TEST_PAUSE holds it with the fresh socket ready
    and not yet in place, and holds the read between taking the socket and
    its receive for longer. The replacement used to go in after Close() had
    shut the old socket down, and the read then waited on a socket nobody
    would shut down: the program reports it still waiting after five seconds.

Usage: python run_vm_flag_tests.py <bin_dir>

<bin_dir> must contain obc(.exe) and obr(.exe). Three things are asserted:

 1. Interpreter/JIT equivalence -- vm_jit_equiv.obs prints the same bytes under
    --jit=off, the default, and --jit=1 (compile everything on first call).
    The output is checked to be non-trivial first: an empty-vs-empty comparison
    would pass on a program that failed to run at all.
 2. Values are validated -- --objeck-stdio=1, --jit=banana and
    --gc-threshold=2x each exit non-zero with a message naming what was
    expected. Every one of these used to be silently accepted. So are values
    too large for their type, which used to wrap: --jit=4294967297 ran as
    --jit=1 on Windows, and --gc-threshold=18446744073709551617 as 1 byte.
 3. The usage text states valid values for every flag, and is the same on
    every platform (it is generated from one string now).
 4. --lib-path actually reaches the VM's native-library loader. The fixture
    calls Cipher.Hash->SHA256, which lives in libobjk_crypto under
    <lib>/native/. A COPY of obr (with the runtime DLLs it needs on Windows)
    runs from a scratch directory that has no lib beside it, with
    OBJECK_LIB_PATH removed: it must FAIL with nothing pointing at the
    libraries, and pass when the flag (or the variable) does. Two earlier
    versions of this check proved nothing: one used a fixture that loaded no
    native library, the next ran the deployed obr from another cwd -- but
    Windows resolves the ..\lib\native fallback against obr.exe's OWN
    directory first, so the deployed binary finds its libraries from anywhere.
 5. An unsupported locale does not stop the program. Python 3 puts
    LC_CTYPE=C.UTF-8 in every child's environment when LANG is unset (PEP 538),
    so this script hands obr exactly that from any shell with no LANG; macOS's C
    library reports it as the composite "C/C.UTF-8/C/C/C/C", which libc++ cannot
    turn into a std::locale, and obr used to exit with a collate_byname message
    before the program ran -- seven failures above that were not the VM's. A
    locale the system does not have (LANG=xx_YY.bogus) is the other shape. Both
    must run the program, print what the default run printed, and still write
    wide characters as UTF-8 (the byte check is POSIX-only: the Windows console
    path reads no locale variable).
 6. A locale the program asks for and the system lacks does not stop the
    program. Runtime->SetLocale("xx_YY.bogus") made the VM build a std::locale
    from the NULL that setlocale returned, and the constructor's exception
    ended the program. With the JIT on, the old VM aborted, which the
    regression runner sees; interpreted, it printed ">>> virtual machine:
    internal error: locale constructed with null <<<" and POSIX obr still
    exited 0, and the runner never runs a program with --jit=off. The VM
    refuses the name now; vm_set_locale_refused.obs must reach its last line
    with no internal error on stderr, interpreted and with every method compiled.
 7. A program that dies inside the VM exits non-zero. Execute prints
    ">>> virtual machine: internal error: ... <<<" and returns -1 when an
    exception escapes the interpreter, and the POSIX entry point returned 0
    regardless, so on Linux and macOS such a program reported success to
    whatever ran it. vm_error_exit.obs reaches that catch through
    Runtime->SetProperty("runtime.test.throw", ...), a key the VM reserves to
    throw on purpose; it must print the line and leave obr non-zero both by
    default and with --jit=1, where the JIT's bridge reports it the same way
    (since #778). vm_thread_error_exit.obs throws the same way from a spawned
    thread's Run, which had no catch and aborted (std::terminate): it must
    print the line and exit non-zero by status, under --jit=off, by default
    and with --jit=1. And a command line that is all flags ("obr --jit=off")
    names no program: that is the usage and a non-zero exit, not a silent
    one (it was a silent exit 0 on POSIX).
 10. The nursery knob and the GC statistics. --nursery (and OBJECK_NURSERY)
    accepts 256k and 64m, refuses 2x and 0 with a message naming the range,
    and the flag wins over a bad variable. gc_nursery_knob.obs runs more minor
    collections with a 256k nursery than with the default -- it reports its
    counters on stderr, since a collection count is not stable enough for the
    differential to compare across -opt levels, so they are read from there and
    its stdout stays the bare PASS line; OBJECK_GC_STATS=1
    prints a summary line with every field; runtime.memory.peak is never below
    runtime.memory.used (the fixture checks that itself). And collection stays
    correct when minor GCs are frequent: obj_size_layout, minor_gc_stress,
    core_thread_gc_stress, gc_minor_closure_capture, gc_zero_field_nursery_end,
    gc_closure_capture_nursery_end and opt_inline_and_or_slots pass with
    --nursery=128k and 256k, interpreted and with every method compiled. (At those sizes an integration-1
    obr lost a zero-field object that was the last allocation before a
    collection, and a closure capture copied just before one.) A v2026.9.4 obr
    fails all of this: it does not know the flag. gc_mt_small_nursery_stress
    then runs 100 times with --nursery=256k, interpreted and with every method
    compiled, on two CPUs where taskset exists: threads finish while others
    force collections, and a collection that landed after a thread's entry
    method returned crashed a mark thread on its null current frame (SIGSEGV
    with no output).
 8. An exception in a call the JIT's bridge made ends the program, not the
    process. Neither backend registers unwind information for the code it
    emits, so a C++ exception thrown under compiled code used to terminate
    obr (SIGABRT) before Execute's catch printed anything; the bridge catches
    it now and reports it as Execute would: the internal-error line, the
    stack, exit status 1. jit_bridge_exception.obs reaches it with
    Runtime->SetProperty("runtime.test.throw", ...) from a native method
    (compiled in every mode), by default through the interpreter the bridge
    nests and under --jit=1 through the bridge's trap callback. The regression
    runner cannot tell the
    abort from the error (an expected runtime error is any non-zero exit with
    output), so the status is named here.
 9. A zero divisor reads the same interpreted and compiled. The interpreter
    printed ">>> Divide by zero <<<" and compiled code ">>> Divide by zero in
    native JIT code <<<" (S4); both print the first now (the text lives in
    core/shared/int_ops.h). bad_runtime_divzero.obs must print exactly that
    line and exit non-zero under --jit=off, the default and --jit=1. The
    regression runner accepts any non-zero exit with output, so it cannot
    see the text.
 11. The heap verifier. OBJECK_GC_VERIFY=1 checks the collector's invariants
    at every collection (core/vm/arch/memory_verify.cpp): the GC stress tests
    and four collection tests pass with the same output with it on, and each
    OBJECK_GC_VERIFY_INJECT fault (field, barrier, mark, terminator) in
    vm_gc_verify_inject.obs stops obr with the verifier's report -- a verifier
    nothing can trip would pass the first half just as well as a correct heap.
 12. Stack-trace method names read like the source. vm_trace_fn_param_format.obs
    faults inside a method with scalar, array, object and function-typed (single,
    nested, doubly nested, function-returning) parameters; the names on its
    unwinding lines must match exactly at -opt s0 and s3 under --jit=off, the
    default and --jit=1. MethodFormatter used to print a function-typed parameter
    as '(a:Int, , , b:Int, ...)~Int' and a mid-list Float[] as 'Float[,]'.
 14. Non-ASCII names end to end. Copies of obc and obr, a library directory
    and the sources sit under a directory named with Latin accents, CJK and a
    character outside the BMP. obc compiles a source there (the argument, the
    library path from OBJECK_LIB_PATH, the libraries it lists and reads, the
    .obe it writes); obr runs the result and loads a native library from that
    library directory, by OBJECK_LIB_PATH and by --lib-path; the program gets a
    non-ASCII argument, reads a non-ASCII variable this script set, sets one a
    child process checks (directly and through CommandOutput's variables), and
    runs CommandOutput with the temp directory on a path with a space. On
    Windows the tools took the CRT's ANSI argv, read the environment through
    getenv_s, loaded libraries with LoadLibraryA and opened files with narrow
    names, so all of it failed there; on Linux and macOS the program's
    arguments were widened byte by byte.
 15. The other tools take non-ASCII names too, each where <bin_dir> has it.
    obu verifies the committed signed fixture (tools/cicd/fixtures/obu_verify)
    from a copy of itself under the non-ASCII directory, given the archive and
    manifest by non-ASCII paths. obb packages a program from a non-ASCII .obe
    and toolchain directory (by -tool_dir and by OBJECK_LIB_PATH) into a
    non-ASCII target and application name, and the packaged launcher (obn,
    from <lib>/native/misc) runs it from another directory, handing it a
    non-ASCII argument, an argument with a space and the environment. On
    Windows all four used the CRT's ANSI argv (and obn its ANSI envp, with no
    quoting for _spawnve), so each failed there.
 16. Non-ASCII text reaches a pipe and a console intact. obd, debugging a
    program under the non-ASCII directory with its output piped, prints the
    binary's path, a source line and the program's output as UTF-8 (in the
    default narrow mode on Windows the first non-ASCII character left wcout
    failed, and the session printed nothing more; the listing wrote UTF-8
    through narrow cout). It also stops at a breakpoint set in a non-ASCII
    source file name: its command scanner knew only ASCII letters, so
    'b debogue_é.obs:4' was an unknown token on every platform. On Windows,
    with the console on code page 437, obu's
    messages and obd's banner read back from the screen as written (obu wrote
    UTF-8 bytes, which the console decoded as code page 437). The console half
    reads the screen buffer of a console it creates, so it needs a session
    that can create one; it reports a skip when it cannot. It reads the
    screen cell by cell and rejoins the lines the console wrapped: a
    double-width character that does not fit at the end of a row moves to
    the next row and leaves a blank cell behind, where the path's length and
    the console's width put it, so read as plain rows the same path held a
    space on the windows-arm64 runner (a 120-cell console) and not on
    windows-x64 (110 cells, the same temp directory).

 17. The call depth. --call-depth (and OBJECK_CALL_DEPTH) sets how deep calls
    may nest, from 256 to 1048576 (default 16384); 255, 1048577, 0 and 'deep'
    are refused with a message naming the range, and the flag wins over a bad
    variable. With --call-depth=300, vm_call_depth_limit.obs recursing 290
    frames deep prints "reached 290 of 300" and 310 frames ends with exactly
    ">>> call stack bounds have been exceeded! <<<" and exit status 1 -- not a
    signal -- under --jit=off, the default and --jit=1. The default maximum
    holds 10,000 frames on a spawned thread in all three modes, and 16,000
    interpreted (a POSIX thread's 8 MB native stack ends compiled recursion
    near 12,000 small frames, with the same error), and ends a runaway
    (20,000) with the same line and status 1; the listing names the innermost
    and outermost frames and counts the rest rather than printing 20,000
    lines. --call-depth=100000 lets a spawned thread recurse 60,000 frames,
    compiled or not: its native stack is sized for the larger maximum. And
    the collector works through a deep stack: with --nursery=256k and the
    heap verifier on, 10,000 frames each hold an object across dozens of
    minor collections and every object is intact afterwards, in all three
    modes. A
    v2026.10.1 obr fails all of this: its call stack was a fixed 256 frames,
    and it does not know the flag.
 17. A heap threshold given with --gc-threshold scales with the live heap.
    It holds as given while a major collection leaves a quarter of it free, and
    follows the live heap (twice what survived) while it does not. Held fixed
    whatever survived, a threshold below the live heap collected on every
    allocation: gc_fixed_threshold_scales.obs, keeping 4,000 objects under
    --gc-threshold=64k, ran 23,539 majors (11-18 s) and runs 8 now. It and
    gc_heap_sizing.obs pass under --gc-threshold=64k and 1m, interpreted, by
    default and with every method compiled; the regression runner passes no VM
    flags, so under it the fixture checks only its data.
 18. A native library's call back into Objeck is bounded. No library in the
    repository calls back, so this builds one with the platform's C++
    compiler (native_callback/callback_lib.cpp; skipped where there is none)
    whose function calls an Objeck method that calls it again. Through it
    (native_callback/vm_native_callback_depth.obs), a 300-deep recursion runs;
    runaways in try blocks recover with "call stack bounds have been exceeded",
    twice, on the main thread and a spawned one; and an unguarded runaway ends
    with exactly the call-stack line and exit status 1 -- under --jit=off, the
    default and --jit=1. Each call back used to get a call stack of its own, so
    nothing bounded the recursion and it died in the OS (0xC00000FD, SIGSEGV)
    with no output. The same library also reads the VMContext it is handed:
    APITools_GetAbiVersion must report 1 and struct_size must cover every
    field lib_api.h declares ("abi 2 1").
 19. Transparent huge pages stay off the stacks of the threads the VM starts
    (Linux only). While vm_thread_stack_pages.obs holds 100 idle threads, every
    thread's 8 MB native stack carries the kernel's no-huge-page flag ("nh" in
    /proc/<pid>/smaps) and holds no huge page, under --jit=off, the default and
    --jit=1. glibc allocated those stacks, and where THP is on for every mapping
    the kernel backed each with a 2 MB page at its first touch: in WSL, 100
    idle threads held 37 MB more (30 MB of it AnonHugePages), 130 MB more with
    --call-depth=100000. The check reads flags, not sizes, so it holds whatever
    the host's THP setting is.
 20. A method holding a Float or function-reference conditional is compiled.
    The compiler passed every conditional's value through an Int store, so the
    JIT gave up on any method with a Float one ("compile failed" under
    OBJECK_JIT_REPORT=1) and it ran interpreted, about 40 times slower in a
    loop, with every answer right -- which only the report can see. With
    OBJECK_JIT_REPORT=1 and --jit=1, jit_conditional_value_types.obs passes and
    its Float conditional methods (SumTernary, Pick, Fill) and function-reference
    ones (ChooseFunc, ApplyChosen) report "compiled".
 21. Float->NaN(), Float->Inf() and Float->NegInf() are compiled. Their opcodes
    (NAN_FLOAT, INF_FLOAT, NEG_INF_FLOAT) were unknown to both JIT backends, so
    one `best := Float->Inf()` left the whole method to the interpreter
    ("unsupported opcode 33") -- every kNN, clustering and min/max loop in
    System.ML and System.AI. With OBJECK_JIT_REPORT=1 and --jit=1,
    jit_float_limits.obs passes, every one of its methods reports "compiled",
    and its stdout, which carries the raw bits of every result, is byte for byte
    what --jit=off prints.
 22. Multi-dimensional array accesses give their index registers back. ArrayIndex
    leaked the register of every later index already in a register (a computed
    index, a cached local, a pinned loop local's copy), so a method with several
    2-D accesses in loops ran the pool dry and was left to the interpreter
    ("compile failed"). With OBJECK_JIT_REPORT=1 and --jit=1,
    jit_array_index_registers.obs passes, its Mahalanobis, Adam and Cube
    methods report "compiled", no method in it reports its register pool out
    of balance, and its stdout (the raw bits of every result) is byte for byte
    what --jit=off prints.
 23. --jit=off and OBJECK_JIT_DISABLE=1 run the interpreter only. A method
    declared `native` (every library method so declared, too) was compiled on
    its first call whatever the setting, so "off" still ran compiled code and
    the nightly differential's s0/off configuration was not an interpreter run.
    With OBJECK_JIT_REPORT=1, jit_off_interprets_native.obs reports no compiled
    method under --jit=off or OBJECK_JIT_DISABLE=1, reports its native Sum and
    Scale compiled with the JIT on, and prints the same stdout all three ways.
 24. The operand-stack reference maps agree with the live stacks
    (OBJECK_GC_ROOTS=audit, docs/GC_ROOTS_DESIGN.md phase 1). The collector
    still marks and relocates every stack word on a guess; the audit computes
    at every collection what the maps say each word is, without changing what
    is marked. Interpreted, with a 256k nursery for frequent collections, on
    fixtures for the and/or slot (gc_cond_value_root, opt_inline_and_or_slots),
    func-ref parameters (closure_nested_capture) and the collections library
    (collect_hash_open): every map builds, every thread's frames account for
    every word on its stack, no word typed as a reference points at nothing,
    and no word typed Int or Float points at an object. get_class_height_test
    has a thread inside Base->GetClass() while another collects: the map of
    GetClass was one word too high after its trap (the one TRAP_RTRN that
    pushes nothing), and a thread parked there was mismatched.
 25. A minor collection leaves an Int alone, whatever its value (#1452). The
    collector relocated every operand-stack word equal to a moved object's old
    address, so an Int holding GetInstanceID() changed under a collection. It now
    skips the words the reference maps type Int or Float (GC_ROOTS_DESIGN.md
    phase 2). gc_int_not_relocated.obs keeps an ID pending across 2,000
    allocating calls and, with --nursery=64k, passes interpreted at -opt s0 and
    s3. Since instance IDs became counters rather than addresses, Objeck code
    can no longer produce an Int equal to an object's address, so this check
    has no trigger left: it guards against a regression in how IDs are kept,
    and it does not show that the reference maps type the stack correctly. The
    negative control that ran the old guess (OBJECK_GC_ROOTS=conservative) and
    expected a failure is gone for the same reason; section 28 restores both
    with a test-only hook (#1473).
 26. A compiled frame's spill slots are roots only while they hold a pending
    value. On AMD64 the entry zeroing was one slot short and left TMP_REG_0
    holding what an earlier method at the same frame pointer had spilled, and
    a slot was never cleared after its reload, so a dead 32 MB array outlived
    every collection. vm_flag_fixtures/jit_stale_spill_slot.obs passes with
    --jit=1 and --jit=off at -opt s0 (the entry-zeroing path) and at -opt s3,
    where the compiler inlines the spilling method into a frame that stays
    live and the reference slot must be cleared on reload (GC roots phases 3
    and 4, docs/GC_ROOTS_DESIGN.md: AMD64 and ARM64). The fixture is outside
    the regression runner's directory because the runner passes no VM flags.
 27. The reference maps type the stack right when compiled code calls back into
    the interpreter (#1475, #1476). A compiled method entered from the
    interpreter is not in the call stack, and the frames a nested interpreter
    runs for it were laid directly over its caller's words, so its own pending
    words were typed by the callee's map: a live reference typed Int was neither
    marked nor relocated, and the nightly heap verifier found typed references
    into the nursery (query_index_differential, query_expr_differential, JIT
    on). Section 24 runs interpreted, so it never saw this. gc_roots_jit_bridge.obs
    runs with the JIT on, its interpreted callee kept interpreted
    (OBJECK_JIT_THRESHOLD), a 64k nursery and the roots audit, at -opt s0 and s3:
    the same four counts as section 24 must be zero. Before the fix the audit
    found hundreds of shifted words at s0 and of over-long frames at s3.
 28. A collection leaves an Int alone when its value IS an object's address
    (#1473). Runtime->TestAddressOf(o) returns an object's address as an Int,
    and 0 unless OBJECK_GC_TEST_HOOKS=1, so ordinary programs cannot reach it.
    vm_flag_fixtures/gc_address_int_pending.obs keeps such an Int pending across
    200 allocations at --nursery=64k. Interpreted it must PASS, and
    OBJECK_GC_ROOTS=conservative (the old guess) must make it FAIL: the negative
    control section 25 lost when instance IDs became counters. Without the
    variable the fixture refuses to run, so a missing hook cannot pass. With the
    JIT on (--jit=1) it must PASS too: a compiled frame spills a pending value the
    reference map proves an Int to a TMP_VAL_* slot the collector never reads
    (GC roots phases 3 and 4: AMD64 and ARM64), and OBJECK_GC_ROOTS=conservative,
    which scans the old window over every slot, must make the compiled run FAIL
    as well, so the typed slots are shown to be what keeps the Int intact.
 29. A fatal compiler error leaves through the command line's own door. The
    compiler's back end ended the process with exit(1) where it could not go
    on, which also killed any host that embedded it (the language server, the
    REPL); it throws CompilerFatal now and obc prints the same text and exits
    with the same status. A library that is not there ('-lib no_such_library')
    must print "Unable to read library: ..." and exit 1 with no "internal
    error" and no .obe, and an executable named as a library must print
    "Unable to use executable ..." and exit 1. The embedding half is
    tools/lsp/tests/run_lsp_tests.py (check_fatal_library).
 30. The loader refuses a malformed program with a message and status 1, never
    a crash. The inputs are what the loader fuzz target (tools/fuzz/loader)
    found, reduced, in vm_flag_fixtures/loader/ as decompressed images; the
    check stamps each with this toolchain's version and compresses it as obc
    does, so the version check cannot refuse it first. A control repacks a
    freshly compiled program the same way and must run, and .obe files shorter
    than the size header must be refused rather than read past their end.
    Then the verification pass (Loader::Verify): the control program with one
    operand changed per rule -- a jump out of its method, a local beyond its
    frame, a call to a class or method that does not exist, an unknown trap
    id, a method that runs off its end, an unknown declaration type, a start
    method that does not exist -- each refused with the rule's message.
 34. The loader refuses a program whose code was changed after it was compiled,
    in every JIT mode, where it used to load it and crash. The rules relate what
    made each value to what it is used as (Loader::Verify, arch/ref_map.h): a
    number read through as a reference, a float used as an integer, an object
    used as an array, class memory in place of an instance, a return at the
    wrong stack height, a literal copied from outside its constant table or
    into too small an array, a method that does not begin by storing its
    parameters or whose parameter count is not its signature's, a call on a new
    object of another class, an instance variable beyond the object's class, and
    the class rules (CLASS_RULES, arch/ref_map.h: on since 2026-11-27): a method
    called on its caller's own instance where the method belongs to an unrelated
    class, two object parameters of unrelated classes stored to each other's
    local, an Int field read as a Float.
    vm_flag_fixtures/loader_verify_control.obs is compiled at -opt s0 and s3;
    each case changes one thing in it (found by pattern, not by position) and
    must be refused with its rule's message and status 1 with the default JIT,
    --jit=off and --jit=1. The unchanged program must run in all three, and
    with OBJECK_VERIFY_ONLY=1 must load, print nothing and exit 0. A virtual
    call whose override was renamed away stops with "Invalid virtual call"
    instead of running the declaration's empty body. And a valid program that
    clears a Nil array (vm_flag_fixtures/nil_array_clear.obs) gets the Nil
    runtime error in all three modes, where it crashed the VM. The limit on a
    method's operand stack (1,000 words above its arguments) is met where it is
    passed: a function given 400,000 pushes is refused at the 1,001st word, where
    the walk used to keep a state for every one of them first (gigabytes) and
    compare afterwards; 1,000 words load and run.
 41. A library method whose body is a trap does not crash the VM when a valid
    program gives it Nil. Such a method is not virtual, so the call never looks
    at the receiver, and 30 handlers read through a Nil one: 'select' on a Nil
    String, Serializer->Write, Deserializer->Read*, Timer->Start and End,
    FileReader->ReadByte, TCPSecureSocket->Close, DllProxy->Unload and
    CallFunction each ended the VM with a segmentation fault in every JIT mode.
    Three functions did the same for a Nil argument (File->GetFullName,
    TCPSocket->Resolve, Runtime->CommandOutput). vm_flag_fixtures/
    nil_trap_receiver.obs makes eleven of the receiver calls with nothing
    guarding them: each must end with status 1 and the Nil runtime error, in
    all three modes, and the three functions must return Nil. Then
    check_nil_trap_probe.py reads lang.obs and calls EVERY public trap-bodied
    method on a Nil receiver, and with each reference argument Nil, in all three
    modes: none may end by a signal or hang. (Recovery under ?-> and try is
    nil_trap_receiver_recovery.obs, in the regression suite.)
 31. A collection leaves an Int[] element alone when its value IS an object's
    address (GC roots phase 6, docs/GC_ROOTS_DESIGN.md section 10). An Int[]
    and an object array shared one heap tag, so the collector scanned every
    Int[] element as a possible reference and relocated one equal to a moved
    object's address, interpreted and compiled, in default mode. The compiler
    now allocates an Int[] with NEW_INT_ARY (INT_ARY_TYPE, never scanned) and
    an object array with NEW_OBJ_ARY. vm_flag_fixtures/gc_address_int_array.obs
    keeps such an address in an Int[] element across 200 allocations at
    --nursery=64k: it must PASS with --jit=off and --jit=1 at -opt s0 and s3,
    and OBJECK_GC_ROOTS=conservative, under which the collector scans an Int[]
    the old way, must make every one of those runs FAIL, so the heap tag is
    shown to be what keeps the element intact.
 32. A call whose arguments already fill most of the register pool still compiles.
    Handing a trap its arguments took three registers beside them to find the
    operand stack's top, and reading its result back took two, so an array
    literal of five to eight strings (every element held in a register until the
    array is built) ran the pool dry at the trap: "compile failed ... no free
    integer register", the whole method left to the interpreter, the most
    common such reason in the regression suite. One register does each now.
    With OBJECK_JIT_REPORT=1 and --jit=1, jit_trap_register_pressure.obs passes,
    its five- and six-string literal methods and its mixed-argument method
    report "compiled" (AMD64; the ARM64 JIT is a separate file), and its stdout
    is byte for byte what --jit=off prints.
 33. A native library may declare the ABI it was built against by exporting
    objk_lib_abi (lib_api.h, OBJK_DECLARE_LIB_ABI). The VM checks it right after
    the library loads, before load_lib: a library that needs a newer VMContext
    than the VM provides, or comes from another toolchain version (VER_NUM), is
    refused with a non-zero exit and a message naming the library and both
    sides' versions; a matching one loads, and so does a library with no export
    (every library shipped today). native_callback/callback_lib.cpp is built four
    ways for this (no export, matching, newer ABI, other toolchain) and
    vm_native_abi.obs loads each.
    33b: a library is loaded by its name. One with '/', '\' or '..' in it is a
    runtime error, though a library is where it points; any other name loads.
 34. An exception that leaves the MAIN thread's interpreter while other threads
    run ends the program by its status, never by a crash. Execute's catch used
    to return at once, past the code that stops the program's threads when Main
    returns: the loader freed the program under four interpreting workers and
    8 runs in 300 of vm_error_exit_with_threads.obs under --jit=off ended with
    an access violation on Windows x64. The failed run now takes the same way
    out as a normal return (halt, wait, free the program only when the threads
    have gone; with one still live, end the process without teardown). The
    fixture runs 100 times under --jit=off and 25 by default and under --jit=1:
    each run prints the internal-error line and exits with the plain failure
    status.
 35. A memory limit that stops the VM from reserving the main thread's call and
    operand stacks is an out-of-memory report, not an abort (POSIX only: an
    address-space limit set with RLIMIT_AS; skipped with a line on macOS, where
    the limit cannot be lowered, on Windows, and wherever a probe child cannot
    be started under one). The reservation is made before the
    program runs; it is now under Execute's own handler, where it used to leave
    Execute and reach the entry point's backstop. Under limits from 96 MB to
    1.5 GB with --call-depth at its maximum, every run either runs the program
    or prints a line of the VM's own (out of memory, or the collector's when
    the limit is below the nursery) and exits 1: no signal, no "terminate
    called".
 36. A function called through a function value is compiled on its own call
    count, whatever else was called through the same call site. A dynamic
    call's operands are the words its arguments take and its return type, not
    a method, yet the interpreter kept JIT state on the instruction: a callee
    the JIT refused marked the site, and compiling any method whose class id
    and method id equalled the site's operands rewrote it; either way every
    other function called there was compiled on its FIRST call. With
    OBJECK_JIT_REPORT=1 and the default threshold,
    jit_dynamic_call_threshold.obs reports Often (24 calls) compiled and Once
    (one call, after a refused callee) not; and in a generated program with a
    1010-method class -- method id 1003 is the return-type code of an Int, so
    for the site whose argument words equal that class's id the two pairs
    coincide -- none of 48 functions called once each through sites of 1 to 48
    argument words is compiled, while the class's own methods are.
 37. A class's table of resolved virtual calls takes memory in proportion to
    its entries. Every insert used to copy the whole table and keep the copy it
    replaced, for readers that might still hold it, until the class was
    destroyed: N declarations resolved for one receiver class held N(N+1)/2
    entries. A generated program whose one concrete class overrides 6,000
    virtual declarations and calls each of them twice through the base type
    peaked at 1,073 MB (23 MB without the calls); its peak resident size
    ([gc-stats] peak_rss_bytes) must now be within 32 MB of the same program
    making no call, with the JIT at its default and off.
 38. The thread-fault registry holds nothing for a thread that can no longer
    be joined. OBJECK_THREAD_FAULT_STATS=1 (a test hook) makes the VM print
    what the registry holds when Main returns: "[thread-faults] records=N
    handles=M". A Thread object started again while its earlier run was still
    going made that run unjoinable, and when it then faulted its message was
    stored under a key no Join could ask for, one for good per repetition:
    thread_fault_registry.obs "abandoned" 200 times left records=200. It must
    leave records=0, and thread_restart_join.obs (a restart while a Join of the
    earlier run is parked, and a restart whose earlier run then faults) must
    leave records=0 handles=0 in each JIT mode. A thread that returned normally
    and was never joined kept its handle's binding, with isolation on or off
    ("unjoined" and "plain" 2000 times left handles=2000): both must leave
    handles=0, and 4,000 such threads must cost under 32 KB of peak resident
    memory each over 500 (9 to 13 KB on Linux x64, all of it the unjoined
    thread's own stack, which this does not change: the bound is a ceiling,
    the registry line is the measurement). Faulted threads that are never
    joined are the one open-ended case, and are capped: "capped" 10000 times
    (ten thousand faulting, unjoined threads) must leave records=4095
    handles=4095 dropped=5904 -- the newest 4096 kept, less the newest one
    that the program joins -- must print the one-line count of dropped faults,
    and its three Joins must report the newest worker's own message, "Thread
    fault record dropped" for the oldest, and nothing for a worker that did
    not fault; "capped" 100 times, under the cap, drops nothing. The hook's
    line also carries peak=N, the most records that were ever waiting for a
    Join at once, counted from the entries themselves after every fault: it
    must be exactly 4096 for "capped" 10000 and for thread_fault_join_many.obs
    (4300 faulted workers joined after they have all ended), never more.
 39. A caller and its callee compiled at the same moment by two threads give
    the right code. A generated program has 24 pairs: a long `Caller`, compiled
    on its first call, that holds a call of a `native` `Leaf` its first call
    does not take. The main thread announces each caller and calls it; a
    second thread waits for the announcement and calls the leaf, so the leaf's
    compile patches the caller's call site while the caller's backend is still
    reading the caller's opcodes. The values must be right in each JIT mode.
    Under a ThreadSanitizer build of obr (docs/design/JIT_CALL_SITE_PATCHING.md
    says how to make one) this section also fails on any data race report
    between PatchCallSites and a compiling backend: there was one per pair,
    24 in every run, until a compile held the call-site lock shared.
 40. A dynamic call site is never written to. Two threads call functions the
    JIT refuses through one site (jit_dynamic_call_shared_site.obs); the
    auto-JIT's "refused" mark used to be stored into the shared instruction
    by both. Under OBJECK_JIT_PATCH_VERIFY=1, which now stops the VM when it
    finds a dynamic call with a non-zero third operand, the program must pass
    at the default threshold and with --jit=1, and its compilable function
    must still be reported compiled after the refused ones went through the
    site.
 41. A direct call site's "refused" mark is stored by one thread at a time.
    Four threads reach each of 48 direct call sites together while the JIT
    refuses the callee (jit_refused_site_threads.obs): each found the site
    unmarked and each stored the mark into the same word with no lock. The
    values must be right, with OBJECK_JIT_PATCH_VERIFY=1, at the default
    threshold, with --jit=1 and with --jit=off, and the JIT must report the
    48 callees refused. Under a ThreadSanitizer build of obr this section
    also fails on any data race report whose two accesses are both writes of
    a call site's mark (StackInstr::SetOperand3 in both stacks). Before the
    mark was stored under the call-site lock the tool reported one in each of
    three runs (with --jit=1 every time, at the default threshold in one of
    the three; it reports a pair of code locations once, not once a site);
    after, none in three runs.
 42. A Thread object started again without a Join does not keep its earlier
    run's native thread. thread_restart_unjoined.obs starts one worker
    object 300 times, each time after the run before it has ended, and joins
    only the last run. Each restart overwrote the earlier thread's handle,
    which nothing then closed or joined: 300 restarts left 598 more memory
    mappings on Linux (the threads' stacks; the program counts them itself)
    and 300 open handles on Windows. With OBJECK_THREAD_FAULT_STATS=1 the
    VM's line must read restarted=306 reclaimed=306 in each JIT mode (the 300
    and the program's 8 warm-up runs, less the first run of each), and, on a
    second run of 2000, restarted=2006 reclaimed=2006. The counts say what
    the VM believes it gave back, so on Linux the mappings are counted too,
    from the program's own line ("mappings: B before, A after N restarts"):
    a run must leave fewer than one more for two restarts (none, on the
    plain VM; a ThreadSanitizer build maps some of its own). A build for a libc other
    than glibc counted every replaced thread as reclaimed while its stack, the
    VM's own mapping, stayed: the counts read 2006 and 2006 and the mappings
    grew by 4012 (measured on glibc with the detach path forced). Such a build
    now leaves the stacks to the libc (make EXTRA_FLAGS=-DOBJECK_LIBC_THREAD_STACKS
    forces that path on glibc: growth 0 to a few, the libc's cache of stacks).
 43. A stream closed while a line read on it is finishing leaves no mark for
    the next stream that gets its number. line_feed_mark_after_close.obs has
    a reader finish a line that ends in a bare CR while the main thread
    closes the stream and opens another whose peer sends LF, X. With
    OBJECK_NATIVE_TEST_PAUSE=line-end-before-mark=700 the reader is held
    between seeing that nothing follows its CR and remembering the stream,
    which is when the close and the open are made; the second stream's first
    byte must still be its LF, over TCP and over a pipe, in each JIT mode.
    Remembered by the number alone, the mark landed on the closed number and
    the second stream read X first (Linux, where the number is reused).
 48. The worked example of a native library, programs/examples/native, builds
    with the platform's C++ compiler (skipped where there is none) and its
    Objeck program passes against it in each JIT mode, so the files that
    docs/native_interface.md tells a reader to copy cannot go stale.
 49. What a program printed reaches a redirected stdout even when a native
    library ends the process while it is taken down. The C runtime writes a
    pipe's last buffer only after the libraries' teardown, so a driver's runtime
    that ended the process there (Qualcomm's QNN provider on Windows on ARM64
    was reported to lose all of a redirected run's output, with status 0) took
    the buffered output with it. native_callback/callback_lib.cpp, once armed,
    ends the process from a destructor; vm_native_teardown.obs prints before
    and after arming it, more than a buffer's worth, and every line must
    arrive, whether Main returns or calls Runtime->Exit, in each JIT mode.
    Unarmed, the same program prints the same lines.

Usage: python run_vm_flag_tests.py <bin_dir> [--unicode-only] [--only name[,name]]

--only runs just the check_<name> functions that contain a name (for example
--only gc_roots or --only int_not_relocated): seconds instead of the ten minutes of a
full run, while iterating on one section. A name that matches nothing lists the choices.

--unicode-only runs sections 14, 15 and 16 alone: how a MinGW (MSYS2) build of the
tools, which CI does not build, is checked by hand.
"""
import concurrent.futures
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time

SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
EXE = ".exe" if os.name == "nt" else ""

passed = 0
failed = 0
# Checks that could not be made although nothing failed: the condition they need is the
# system's to grant (section 43: a closed handle given to the next stream) and it was not
# granted in any of the runs allowed. Each is printed as [UNCOVERED] and the count is in the
# last lines, so a run that passed without them does not read like one that made them.
uncovered = 0


def check(name, ok, detail=""):
    global passed, failed
    if ok:
        passed += 1
        print(f"  [PASS] {name}")
    else:
        failed += 1
        print(f"  [FAIL] {name}: {detail}")


def uncover(name):
    global uncovered
    uncovered += 1
    print(f"  [UNCOVERED] {name}")


def run(cmd, env=None, cwd=None, timeout=120):
    try:
        p = subprocess.run(cmd, cwd=cwd, env=env, stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=timeout)
    except subprocess.TimeoutExpired as e:
        return -999, e.stdout or b"", (e.stderr or b"") + b"\n<timed out>"
    return p.returncode, p.stdout, p.stderr


def mt_cpu_pin_prefix():
    """A taskset prefix confining a run to two CPUs, or [] when that is not possible.

    The multithreaded small-nursery loop only exercises its window when threads
    outnumber CPUs (see check_nursery_and_gc_stats). Returns [] on a host with no
    taskset (Windows, macOS) and on a host already limited to two CPUs or fewer,
    where the run is confined anyway. The pair is picked from this process's own
    affinity mask and offset by pid, so two copies of this script running side by
    side do not pile onto the same cores.
    """
    if not hasattr(os, "sched_getaffinity") or not shutil.which("taskset"):
        return []
    cpus = sorted(os.sched_getaffinity(0))
    if len(cpus) <= 2:
        return []
    first = (os.getpid() * 2) % len(cpus)
    pair = (cpus[first], cpus[(first + 1) % len(cpus)])
    return ["taskset", "-c", f"{pair[0]},{pair[1]}"]


def mt_oversubscribe_workers():
    """How many copies of the fixture to run at once when pinning is unavailable.

    Starves the same window from the other end: rather than confining one run to
    two CPUs, run enough copies that the fixture's threads outnumber the host's
    CPUs by about MT_OVERSUBSCRIBE. Returns 1 when the CPU count is unknown or
    small enough that a single copy already oversubscribes the host.
    """
    cpus = os.cpu_count()
    if not cpus:
        return 1
    workers = -(-cpus * MT_OVERSUBSCRIBE // MT_FIXTURE_THREADS)
    return max(1, min(workers, MT_NURSERY_LOOP_RUNS))


def only_names(args):
    """The names after --only (comma-separated, or --only=a,b), or [] when absent."""
    names = []
    for i, arg in enumerate(args):
        if arg == "--only" and i + 1 < len(args):
            names += args[i + 1].split(",")
        elif arg.startswith("--only="):
            names += arg[len("--only="):].split(",")
    return [n for n in names if n]


def run_only(names, obc, obr, env, bin_dir):
    # One section while iterating: the whole run takes about ten minutes. A name matches
    # any check_<name> function containing it, in the order the full run reaches them;
    # only the checks that take the standard four arguments can be picked.
    import inspect
    standard = ["obc", "obr", "env", "bin_dir"]
    funcs = [(n, f) for n, f in list(globals().items())
             if n.startswith("check_") and callable(f)
             and list(inspect.signature(f).parameters) == standard]
    picked = [(n, f) for n, f in funcs if any(w in n for w in names)]
    if not picked:
        print("--only matched no check; available: " + ", ".join(n[len("check_"):] for n, _ in funcs))
        return 2
    for n, f in picked:
        print(f"  -- {n}")
        f(obc, obr, env, bin_dir)
    return finish()


def main():
    # Sections 14 and 15 quote non-ASCII output in a failure's detail, and
    # stdout may be a pipe in the ANSI code page (it is on the hosted Windows
    # runners): escape what it cannot hold rather than die mid-report.
    sys.stdout.reconfigure(errors="backslashreplace")
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    bin_dir = os.path.abspath(sys.argv[1])
    unicode_only = "--unicode-only" in sys.argv[2:]
    obc = os.path.join(bin_dir, "obc" + EXE)
    obr = os.path.join(bin_dir, "obr" + EXE)
    lib_dir = os.path.join(os.path.dirname(bin_dir), "lib")
    for p in (obc, obr):
        if not os.path.exists(p):
            print(f"ERROR: missing {p}")
            return 2

    env = dict(os.environ)
    env["OBJECK_LIB_PATH"] = lib_dir + os.sep
    src = os.path.join(SCRIPT_DIR, "vm_jit_equiv.obs")
    obe = os.path.join(SCRIPT_DIR, "vm_jit_equiv.obe")

    print("Objeck VM flag tests")
    print(f"  bin: {bin_dir}\n")

    if unicode_only:
        check_unicode_names(obc, obr, bin_dir, lib_dir)
        check_unicode_tools(obc, bin_dir, lib_dir)
        check_unicode_text_out(obc, bin_dir, lib_dir)
        return finish()

    only = only_names(sys.argv[2:])
    if only:
        return run_only(only, obc, obr, env, bin_dir)

    rc, out, err = run([obc, "-src", src, "-dest", obe], env=env, cwd=bin_dir)
    check("fixture compiles", rc == 0 and os.path.exists(obe), err.decode(errors="replace")[-300:])
    if rc != 0:
        return finish()

    # ---- 1. equivalence -------------------------------------------------------
    runs = {}
    for label, flags in (("default", []), ("jit=off", ["--jit=off"]), ("jit=1", ["--jit=1"])):
        rc, out, err = run([obr] + flags + [obe], env=env, cwd=bin_dir)
        runs[label] = (rc, out)
        check(f"program exits 0 under {label}", rc == 0, f"rc={rc} stderr={err.decode(errors='replace')[-200:]}")

    base = runs["default"][1]
    # Non-trivial first, or two failures would compare equal.
    check("program output is non-trivial", b"fib digest=" in base and b"done" in base and len(base) > 200,
          f"got {len(base)} bytes: {base[:120]!r}")
    check("interpreter (--jit=off) output is byte-identical to the JIT'd run",
          runs["jit=off"][1] == base, f"differs; off={runs['jit=off'][1][:200]!r}")
    check("--jit=1 (compile on first call) output is byte-identical",
          runs["jit=1"][1] == base, f"differs; jit=1={runs['jit=1'][1][:200]!r}")

    # ---- 2. validation ----------------------------------------------------------
    for flag, expect in (("--objeck-stdio=1", b"expected 'binary', 'utf16' or 'utf8'"),
                         ("--jit=banana", b"expected 'off' or a positive call count"),
                         ("--jit=0", b"expected 'off' or a positive call count"),
                         ("--gc-threshold=2x", b"expected <number>(k|m|g)"),
                         ("--nursery=2x", b"--nursery: expected <number>(k|m) from 64k to 128m"),
                         ("--nursery=0", b"--nursery: expected <number>(k|m) from 64k to 128m"),
                         ("--nursery=1g", b"--nursery: expected <number>(k|m) from 64k to 128m"),
                         ("--jit=9223372036854775808", b"expected 'off' or a positive call count"),
                         ("--jit=99999999999999999999", b"expected 'off' or a positive call count"),
                         ("--gc-threshold=18446744073709551617", b"expected <number>(k|m|g)"),
                         ("--gc-threshold=99999999999g", b"expected <number>(k|m|g)"),
                         ("--call-depth=255", b"--call-depth: expected a number of frames from 256 to 1048576"),
                         ("--call-depth=1048577", b"--call-depth: expected a number of frames from 256 to 1048576"),
                         ("--call-depth=0", b"--call-depth: expected a number of frames from 256 to 1048576"),
                         ("--call-depth=deep", b"--call-depth: expected a number of frames from 256 to 1048576")):
        rc, out, err = run([obr, flag, obe], env=env, cwd=bin_dir)
        check(f"{flag} is refused with a message naming what was expected",
              rc != 0 and expect in err, f"rc={rc} stderr={err.decode(errors='replace')[-200:]!r}")

    # A gigabyte is 2^30. The old parser used 2^40, so 1g asked for a terabyte.
    rc, out, err = run([obr, "--gc-threshold=1g", obe], env=env, cwd=bin_dir)
    check("--gc-threshold=1g runs (a gigabyte, not a terabyte)", rc == 0 and out == base,
          f"rc={rc} stderr={err.decode(errors='replace')[-200:]!r}")

    # ---- 3. usage -------------------------------------------------------------
    rc, out, err = run([obr], env=env, cwd=bin_dir)
    usage = (out + err).decode(errors="replace")
    check("no-argument usage exits non-zero", rc != 0, f"rc={rc}")
    for needle in ("--gc-threshold=<size>", "<number>(k|m|g)", "--nursery=<size>", "--call-depth=<frames>", "--jit=off|<calls>",
                   "--lib-path=<dir>", "--objeck-stdio=binary|utf16|utf8"):
        check(f"usage states valid values: {needle}", needle in usage, usage[:400])

    # ---- 4. --lib-path reaches the native-library loader ----------------------------
    native_src = os.path.join(SCRIPT_DIR, "vm_lib_path_native.obs")
    native_obe = os.path.join(SCRIPT_DIR, "vm_lib_path_native.obe")
    rc, out, err = run([obc, "-src", native_src, "-lib", "cipher", "-dest", native_obe], env=env, cwd=bin_dir)
    check("native-library fixture compiles", rc == 0 and os.path.exists(native_obe), err.decode(errors="replace")[-300:])
    if rc == 0:
        # A copy of obr in a directory with no lib beside it: the exe-relative
        # fallback has nowhere to go, so only the flag or the variable can
        # supply the library directory.
        scratch = tempfile.mkdtemp(prefix="objeck-libpath-")
        scratch_bin = os.path.join(scratch, "bin")
        os.mkdir(scratch_bin)
        shutil.copy2(obr, scratch_bin)
        for entry in os.listdir(bin_dir):
            if entry.lower().endswith(".dll"):
                shutil.copy2(os.path.join(bin_dir, entry), scratch_bin)
        scratch_obr = os.path.join(scratch_bin, os.path.basename(obr))
        try:
            bare = {k: v for k, v in os.environ.items() if k != "OBJECK_LIB_PATH"}
            rc, out, err = run([scratch_obr, native_obe], env=bare, cwd=scratch_bin)
            check("without --lib-path or OBJECK_LIB_PATH the native library cannot be loaded (control)",
                  rc != 0 and b"native lib loaded" not in out,
                  f"rc={rc} out={out[-120:]!r} -- the control passed, so the flag test below proves nothing")
            rc, out, err = run([scratch_obr, "--lib-path=" + lib_dir, native_obe], env=bare, cwd=scratch_bin)
            check("--lib-path=<lib root> lets obr load <lib>/native/libobjk_crypto",
                  rc == 0 and b"native lib loaded" in out,
                  f"rc={rc} out={out[-120:]!r} stderr={err.decode(errors='replace')[-200:]!r}")
            with_env = dict(bare)
            with_env["OBJECK_LIB_PATH"] = lib_dir
            rc, out, err = run([scratch_obr, native_obe], env=with_env, cwd=scratch_bin)
            check("OBJECK_LIB_PATH=<lib root> does the same (the flag and the variable agree)",
                  rc == 0 and b"native lib loaded" in out,
                  f"rc={rc} out={out[-120:]!r} stderr={err.decode(errors='replace')[-200:]!r}")
        finally:
            shutil.rmtree(scratch, ignore_errors=True)

    # ---- 5. an unsupported locale does not stop the program ---------------------
    wide_src = os.path.join(SCRIPT_DIR, "vm_locale_wide.obs")
    wide_obe = os.path.join(SCRIPT_DIR, "vm_locale_wide.obe")
    rc, out, err = run([obc, "-src", wide_src, "-dest", wide_obe], env=env, cwd=bin_dir)
    check("wide-output fixture compiles", rc == 0 and os.path.exists(wide_obe), err.decode(errors="replace")[-300:])
    wide = "wide: héllo wörld 世界".encode("utf-8")
    for label, overrides in (("LC_CTYPE=C.UTF-8 with no LANG", {"LC_CTYPE": "C.UTF-8"}),
                             ("LANG=xx_YY.bogus", {"LANG": "xx_YY.bogus"})):
        loc_env = {k: v for k, v in env.items() if k != "LANG" and not k.startswith("LC_")}
        loc_env.update(overrides)
        rc, out, err = run([obr, obe], env=loc_env, cwd=bin_dir)
        check(f"program runs under {label} and prints what the default run printed",
              rc == 0 and out == base, f"rc={rc} stderr={err.decode(errors='replace')[-200:]!r}")
        if os.name != "nt" and os.path.exists(wide_obe):
            rc, out, err = run([obr, wide_obe], env=loc_env, cwd=bin_dir)
            check(f"wide characters are written as UTF-8 under {label}",
                  rc == 0 and wide in out,
                  f"rc={rc} out={out[-80:]!r} stderr={err.decode(errors='replace')[-200:]!r}")

    # ---- 6. a locale the program asks for and the system lacks is refused ----------
    loc_src = os.path.join(SCRIPT_DIR, "vm_set_locale_refused.obs")
    loc_obe = os.path.join(SCRIPT_DIR, "vm_set_locale_refused.obe")
    rc, out, err = run([obc, "-src", loc_src, "-dest", loc_obe], env=env, cwd=bin_dir)
    check("set-locale fixture compiles", rc == 0 and os.path.exists(loc_obe), err.decode(errors="replace")[-300:])
    if rc == 0:
        for label, flags in (("jit=off", ["--jit=off"]), ("jit=1", ["--jit=1"])):
            rc, out, err = run([obr] + flags + [loc_obe], env=env, cwd=bin_dir)
            check(f"SetLocale with a name the system lacks is refused and the program finishes ({label})",
                  rc == 0 and out.rstrip().endswith(b"set-locale: done") and b"internal error" not in err,
                  f"rc={rc} out={out[-160:]!r} stderr={err.decode(errors='replace')[-200:]!r}")

    # ---- 7. a program that dies inside the VM exits non-zero ------------------------
    # Execute's catch prints the line and returns -1; the POSIX entry point used
    # to return 0 regardless. The regression runner proves the same thing more
    # coarsely (the fixture is # EXPECT_RUNTIME_ERROR); this names the message
    # and the status, twice. By default Main runs once and is interpreted, so
    # the exception reaches Execute's catch. With --jit=1 every method is
    # compiled and the exception is thrown under compiled code, where the JIT's
    # bridge catches it and reports it the same way; before #778 that run
    # aborted the process without printing the line.
    err_src = os.path.join(SCRIPT_DIR, "vm_error_exit.obs")
    err_obe = os.path.join(SCRIPT_DIR, "vm_error_exit.obe")
    rc, out, err = run([obc, "-src", err_src, "-dest", err_obe], env=env, cwd=bin_dir)
    check("VM-error fixture compiles", rc == 0 and os.path.exists(err_obe), err.decode(errors="replace")[-300:])
    if rc == 0:
        for label, flags in (("by default", []), ("with --jit=1", ["--jit=1"])):
            rc, out, err = run([obr] + flags + [err_obe], env=env, cwd=bin_dir)
            check(f"the reserved runtime.test.throw key stops the program with an internal error, {label}",
                  b"before" in out and b"after" not in out and b">>> virtual machine: internal error:" in err,
                  f"rc={rc} out={out[-80:]!r} stderr={err.decode(errors='replace')[-200:]!r}")
            check(f"obr exits non-zero after that internal error, {label} (was 0 on POSIX)", rc != 0, f"rc={rc}")

    # The same exception on a spawned thread: AsyncMethodCall had no catch, so it
    # left the thread entry point and std::terminate aborted the process with
    # nothing from the VM. A signal reads as a negative rc here on POSIX; on
    # Windows abort() exits 3, which the line check rules out.
    thr_src = os.path.join(SCRIPT_DIR, "vm_thread_error_exit.obs")
    thr_obe = os.path.join(SCRIPT_DIR, "vm_thread_error_exit.obe")
    rc, out, err = run([obc, "-src", thr_src, "-dest", thr_obe], env=env, cwd=bin_dir)
    check("thread VM-error fixture compiles", rc == 0 and os.path.exists(thr_obe), err.decode(errors="replace")[-300:])
    if rc == 0:
        for label, flags in (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"])):
            rc, out, err = run([obr] + flags + [thr_obe], env=env, cwd=bin_dir, timeout=120)
            detail = f"rc={rc} out={out[-80:]!r} stderr={err.decode(errors='replace')[-300:]!r}"
            check(f"an exception escaping a spawned thread is reported as an internal error, {label}",
                  b"before" in out and b"after" not in out
                  and b">>> virtual machine: internal error: deliberate worker exception" in err, detail)
            check(f"and obr exits non-zero by status, not by a signal, {label}", rc > 0, detail)

    # Every argument a flag, no program: Execute returns -1 for that without a
    # word, and the POSIX entry point turned it into a silent exit 0.
    rc, out, err = run([obr, "--jit=off"], env=env, cwd=bin_dir)
    check("--jit=off with no program prints the usage and exits non-zero",
          rc != 0 and b"Usage: obr" in (out + err),
          f"rc={rc} out={out[-80:]!r} stderr={err.decode(errors='replace')[-200:]!r}")

    # ---- 8. an exception in a bridge call ends the program, not the process ----
    # The fixture's Format is native, so both runs reach the bridge: by default
    # Runtime->SetProperty, a library function called once, runs in the
    # interpreter the bridge nests; under --jit=1 it is compiled and its trap
    # throws under the bridge's callback. On the old VM both aborted (a signal, no line of the VM's), and
    # the regression runner counted the abort as the expected error.
    ex_src = os.path.join(SCRIPT_DIR, "jit_bridge_exception.obs")
    ex_obe = os.path.join(SCRIPT_DIR, "jit_bridge_exception.obe")
    rc, out, err = run([obc, "-src", ex_src, "-dest", ex_obe], env=env, cwd=bin_dir)
    check("bridge-exception fixture compiles", rc == 0 and os.path.exists(ex_obe), err.decode(errors="replace")[-300:])
    if rc == 0:
        for label, flags in (("default", []), ("jit=1", ["--jit=1"])):
            rc, out, err = run([obr] + flags + [ex_obe], env=env, cwd=bin_dir)
            detail = f"rc={rc} out={out[-80:]!r} stderr={err.decode(errors='replace')[-300:]!r}"
            check(f"under {label} the exception is reported as an internal error, with the stack",
                  b"before" in out and b"after" not in out
                  and b">>> virtual machine: internal error:" in err and b"Unwinding local stack" in err
                  and b"terminating" not in err,
                  detail)
            check(f"under {label} obr exits 1, not by a signal", rc == 1, detail)

    # ---- 9. one divide-by-zero message on every path --------------------------
    dz_src = os.path.join(SCRIPT_DIR, "bad_runtime_divzero.obs")
    dz_obe = os.path.join(SCRIPT_DIR, "bad_runtime_divzero.obe")
    rc, out, err = run([obc, "-src", dz_src, "-dest", dz_obe], env=env, cwd=bin_dir)
    check("divide-by-zero fixture compiles", rc == 0 and os.path.exists(dz_obe), err.decode(errors="replace")[-300:])
    if rc == 0:
        for label, flags in (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"])):
            rc, out, err = run([obr] + flags + [dz_obe], env=env, cwd=bin_dir)
            text = err.decode(errors="replace") + out.decode(errors="replace")
            lines = [l.strip() for l in text.splitlines() if "Divide by zero" in l]
            detail = f"rc={rc} lines={lines!r}"
            check(f'under {label} a zero divisor prints ">>> Divide by zero <<<" and nothing else about it',
                  lines == [">>> Divide by zero <<<"], detail)
            check(f"under {label} obr exits non-zero after the divide by zero", rc != 0, detail)

    check_trace_signatures(obc, obr, env, bin_dir)

    check_nursery_and_gc_stats(obc, obr, env, bin_dir, obe, base)

    check_call_depth(obc, obr, env, bin_dir)

    check_gc_threshold_scales(obc, obr, env, bin_dir)

    check_native_callback_depth(obc, obr, env, bin_dir)
    check_native_teardown_output(obc, obr, env, bin_dir)
    check_native_abi_declaration(obc, obr, env, bin_dir)
    check_native_library_name(obc, obr, env, bin_dir)
    check_native_example(obc, obr, env, bin_dir)

    check_thread_stack_pages(obc, obr, env, bin_dir)

    check_conditionals_compiled(obc, obr, env, bin_dir)

    check_float_limits_compiled(obc, obr, env, bin_dir)

    check_array_index_registers(obc, obr, env, bin_dir)

    check_trap_register_pressure(obc, obr, env, bin_dir)

    check_cpu_count_affinity(obc, obr, env, bin_dir)

    check_jit_off_interprets_native(obc, obr, env, bin_dir)
    check_dynamic_call_threshold(obc, obr, env, bin_dir)
    check_jit_compile_race(obc, obr, env, bin_dir)
    check_dynamic_site_unwritten(obc, obr, env, bin_dir)
    check_refused_site_marks(obc, obr, env, bin_dir)
    check_thread_restart_unjoined(obc, obr, env, bin_dir)
    check_line_feed_mark_after_close(obc, obr, env, bin_dir)
    check_tls_select_records(obc, obr, env, bin_dir)
    check_select_line_end(obc, obr, env, bin_dir)
    check_select_reader_race(obc, obr, env, bin_dir)
    check_tls_select_before_handshake(obc, obr, env, bin_dir)
    check_virtual_table_memory(obc, obr, env, bin_dir)

    check_compiler_fatal(obc, obr, env, bin_dir)
    check_model_bundle_run(obc, obr, env, bin_dir)

    check_gc_roots_audit(obc, obr, env, bin_dir)

    check_signal_dispatch(obc, obr, env, bin_dir)
    check_file_fifo_gc_park(obc, obr, env, bin_dir)
    check_fifo_line_ack(obc, obr, env, bin_dir)
    check_tls_byte_read_eof(obc, obr, env, bin_dir)
    check_tls_read_order(obc, obr, env, bin_dir)
    check_tls_select_read(obc, obr, env, bin_dir)
    check_dtls_accept_handoff(obc, obr, env, bin_dir)
    check_udp_fallback_close(obc, obr, env, bin_dir)
    check_tls_listen_close_race(obc, obr, env, bin_dir)
    check_vm_exit_flush(obc, obr, env, bin_dir)
    check_stw_watchdog(obc, obr, env, bin_dir)
    check_thread_fault_isolation(obc, obr, env, bin_dir)
    check_thread_fault_registry(obc, obr, env, bin_dir)

    check_int_not_relocated(obc, obr, env, bin_dir)

    check_entry_zeroes_spill_slots(obc, obr, env, bin_dir)

    check_gc_roots_jit_bridge(obc, obr, env, bin_dir)

    check_address_int_pending(obc, obr, env, bin_dir)

    check_loader_rejects_malformed(obc, obr, env, bin_dir)
    check_loader_refuses_changed(obc, obr, env, bin_dir)
    check_loader_generic_arguments(obc, obr, env, bin_dir)
    check_native_handle_words(obc, obr, env, bin_dir)
    check_library_handle_words(obc, obr, env, bin_dir)
    check_nil_trap_receiver(obc, obr, env, bin_dir)
    check_loader_depth_limit(obc, obr, env, bin_dir)
    check_address_int_array(obc, obr, env, bin_dir)

    check_error_exit_with_threads(obc, obr, env, bin_dir)
    check_startup_memory_limit(obc, obr, env, bin_dir)

    # ---- 11. the heap verifier (OBJECK_GC_VERIFY) ----------------------------------
    verify_section(obc, obr, env, bin_dir)

    check_binary_stdio_utf8(obc, obr, env, bin_dir)

    check_unicode_names(obc, obr, bin_dir, lib_dir)

    check_unicode_tools(obc, bin_dir, lib_dir)

    check_unicode_text_out(obc, bin_dir, lib_dir)

    return finish()


# non-ASCII text used by section 14, spelled with escapes so this file's own
# encoding cannot matter
UNI_DIR = "donn\u00e9es_\u65e5\u672c_\U0001F642"
UNI_ARG = "arg_\u00f1_\u65e5\u672c_\U0001F642"
UNI_VALUE = "valeur_\u00e9_\u65e5\u672c_\U0001F642"
UNI_GET_NAME = "OBJK_GET_\u00dcN\u00cf_\u65e5\u672c"

# The child the fixture runs: exits 0 when the variable named by its last
# argument holds UNI_VALUE. (The fixture names an ASCII variable on POSIX:
# system() runs /bin/sh, and dash drops from the environment any name that is
# not a shell identifier, so a non-ASCII name never reaches the child there.)
UNI_CHILD = (
    "import os, sys\n"
    f"sys.exit(0 if os.environ.get(sys.argv[-1]) == {UNI_VALUE!r} else 1)\n"
)


def copy_runtime_dlls(bin_dir, dest):
    """The runtime DLLs the tools load on Windows, not the large optional ones."""
    for entry in os.listdir(bin_dir):
        path = os.path.join(bin_dir, entry)
        if entry.lower().endswith(".dll") and os.path.getsize(path) < 8 * 1024 * 1024:
            shutil.copy2(path, dest)


# the bytes the committed obu_verify manifest lists a hash for, as
# tools/cicd/test_obu_verify.py writes them
OBU_PAYLOAD = b"objeck obu verify fixture; content is irrelevant, its hash is not\n"
OBU_PAYLOAD_NAME = "obu-verify-fixture.bin"
OBU_FIXTURES = os.path.join(SCRIPT_DIR, "..", "..", "tools", "cicd", "fixtures", "obu_verify")


# The fixture section 16 debugs: a non-ASCII string in its source and output
UNI_TEXT = "texte_\u00e9_\u65e5\u672c_\U0001F642"
DEBUG_FIXTURE = (
    "class DebugUnicodeText {\n"
    "  function : Main(args : String[]) ~ Nil {\n"
    f"    text := \"{UNI_TEXT}\";\n"
    "    text->PrintLine();\n"
    "  }\n"
    "}\n"
)

# Reads back the screen buffer of the console owned by process argv[1] and
# writes its lines, with that console's output code page, to stdout as UTF-8.
# Run as its own process: it must leave its own console to attach to that one.
#
# The screen is read as CHAR_INFO cells (ReadConsoleOutputW), not as the
# fixed-width rows of characters ReadConsoleOutputCharacterW gives, and the
# lines are put back together the way the console host broke them: a
# double-width (CJK) character fills two cells, marked leading and trailing,
# and is kept once; a row whose text reaches its last cell continues on the
# next row; and a row whose last cell is blank while the next row begins with
# a leading cell continues too -- that blank is the cell the double-width
# character could not fit in before it moved down, not a space anyone wrote.
# (The host writes that padding with the current attributes, so the cells
# alone cannot tell it from a space; a space a program wrote right before a
# double-width character that lands there is dropped the same way, which no
# text this script expects contains.) Any other row ends a line. With the
# plain character read, a long path wrapped at a column that depended on the
# temp directory's length and the console's width, and a padding space
# appeared inside the path on one runner and not another.
CONSOLE_READER = r'''
import ctypes, sys
from ctypes import wintypes as W
k = ctypes.WinDLL("kernel32", use_last_error=True)
class COORD(ctypes.Structure): _fields_ = [("X", ctypes.c_short), ("Y", ctypes.c_short)]
class RECT(ctypes.Structure): _fields_ = [("L", ctypes.c_short), ("T", ctypes.c_short), ("R", ctypes.c_short), ("B", ctypes.c_short)]
class INFO(ctypes.Structure): _fields_ = [("size", COORD), ("cursor", COORD), ("attr", W.WORD), ("win", RECT), ("max", COORD)]
class CELL(ctypes.Structure): _fields_ = [("ch", ctypes.c_wchar), ("attr", W.WORD)]
LEADING, TRAILING = 0x0100, 0x0200
k.CreateFileW.restype = W.HANDLE
k.FreeConsole()
if not k.AttachConsole(int(sys.argv[1])):
    sys.exit(2)
h = W.HANDLE(k.CreateFileW("CONOUT$", 0xC0000000, 3, None, 3, 0, None))
info = INFO()
k.GetConsoleScreenBufferInfo(h, ctypes.byref(info))
width, rows = info.size.X, info.cursor.Y + 1
cells = []
y = 0
while y < rows:
    count = min(16, rows - y)
    chunk = (CELL * (width * count))()
    region = RECT(0, y, width - 1, y + count - 1)
    if not k.ReadConsoleOutputW(h, chunk, COORD(width, count), COORD(0, 0), ctypes.byref(region)):
        sys.exit(3)
    cells.extend(chunk[r * width:(r + 1) * width] for r in range(count))
    y += count
cp = k.GetConsoleOutputCP()
k.FreeConsole()
out = []
for y, row in enumerate(cells):
    text = "".join(c.ch for c in row if not c.attr & TRAILING)
    last = row[-1]
    following = cells[y + 1][0] if y + 1 < len(cells) else None
    if last.attr & TRAILING or last.ch != " ":
        out.append(text)
    elif following is not None and following.attr & LEADING:
        out.append(text[:-1])
    else:
        out.append(text.rstrip(" ") + "\n")
sys.stdout.buffer.write(("%d\n" % cp).encode() + "".join(out).encode("utf-8", "surrogatepass"))
'''
CONSOLE_DONE = "OBJK_CONSOLE_DONE"


def console_screen(command, env, expect=(), timeout=60):
    """Runs 'command' in a new console whose code page is 437 and returns
    (code page, screen text), or None when no console could be read. The
    command is a cmd line: name its non-ASCII parts with %VARIABLES% from env,
    which cmd expands in UTF-16 (a batch file would be read in code page 437).
    The screen text is the console's lines, each ending in a newline, with a
    line the console wrapped put back together (see CONSOLE_READER). It is
    read until it holds the done marker and every text in 'expect' (compared
    as on_screen does), up to the timeout, rather than once after a fixed
    delay: a read can land between the process's output and the console host
    showing it."""
    import time
    proc = subprocess.Popen(f'cmd.exe /d /k "chcp 437 >nul & {command} & echo {CONSOLE_DONE}"',
                            env=env, creationflags=subprocess.CREATE_NEW_CONSOLE)
    screen = None
    try:
        deadline = time.time() + timeout
        while time.time() < deadline:
            time.sleep(0.5)
            r = subprocess.run([sys.executable, "-c", CONSOLE_READER, str(proc.pid)], capture_output=True)
            if r.returncode != 0:
                continue
            cp, _, text = r.stdout.decode("utf-8", "replace").partition("\n")
            screen = (int(cp), text)
            # cmd /k does not echo its command, so the marker appears once
            # the command is done
            if CONSOLE_DONE in text and all(on_screen(e) in on_screen(text) for e in expect):
                break
    finally:
        proc.kill()
    return screen


def on_screen(text):
    """'text' compared as a console screen can hold it. A character outside
    the BMP reads back from the screen buffer either whole or as U+FFFD,
    depending on how it was written (cmd's own echo gives U+FFFD), so both
    sides of a comparison drop those and compare the rest, spaces included."""
    return "".join(c for c in text if ord(c) <= 0xFFFF and c != "\ufffd")


def screen_tail(text, size=700):
    """The end of a screen for a failure message."""
    return text.strip()[-size:]


def check_unicode_text_out(obc, bin_dir, lib_dir):
    """16. Non-ASCII text to a pipe and to a console (see the module docstring)."""
    obd = os.path.join(bin_dir, "obd" + EXE)
    obu = os.path.join(bin_dir, "obu" + EXE)
    scratch = tempfile.mkdtemp(prefix="objeck-unicode-text-")
    try:
        root = os.path.join(scratch, UNI_DIR)
        os.makedirs(root)
        env = {k: v for k, v in os.environ.items() if k != "OBJECK_LIB_PATH"}
        env["OBJECK_LIB_PATH"] = lib_dir + os.sep

        src = os.path.join(root, "debogue_é.obs")
        obe = os.path.join(root, "debogue_é.obe")
        with open(src, "w", encoding="utf-8", newline="\n") as f:
            f.write(DEBUG_FIXTURE)
        commands = os.path.join(scratch, "commands.txt")
        with open(commands, "w", encoding="utf-8", newline="\n") as f:
            f.write("b debogue_é.obs:4\nr\nl\nc\nq\n")

        if os.path.exists(obd):
            rc, out, err = run([obc, "-src", src, "-dest", obe, "-debug"], env=env, cwd=bin_dir)
            if not os.path.exists(obe):
                check("the obd fixture compiles", False, (out + err).decode("utf-8", "replace")[-300:])
            else:
                with open(commands, "rb") as stdin:
                    p = subprocess.run([obd, "-bin", obe, "-src_dir", root], stdin=stdin,
                                       stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env,
                                       cwd=scratch, timeout=120)
                text = p.stdout.decode("utf-8", "replace")
                detail = f"rc={p.returncode} out={text[-400:]!r}"
                check("obd prints a non-ASCII binary path to a pipe as UTF-8", obe in text, detail)
                check("obd stops at a breakpoint set in a non-ASCII file name",
                      "break: file='debogue_é.obs:4'" in text, detail)
                check("obd lists a non-ASCII source line to a pipe as UTF-8",
                      f'text := "{UNI_TEXT}"' in text, detail)
                check("obd passes a debugged program's non-ASCII output to a pipe as UTF-8",
                      re.search(r"^(> )?" + re.escape(UNI_TEXT) + r"\s*$", text, re.M) is not None, detail)
        else:
            print(f"  [SKIP] obd pipe checks: no {obd}")

        if os.name != "nt":
            return

        # ---- the console, on code page 437
        console_env = dict(env)
        console_env["OBJK_T_ROOT"] = root
        manifest_dir = os.path.join(root, "manifeste_ü_日本")
        os.makedirs(manifest_dir)
        for name in ("SHA256SUMS", "SHA256SUMS.minisig"):
            shutil.copy2(os.path.join(OBU_FIXTURES, name), manifest_dir)
        with open(os.path.join(manifest_dir, OBU_PAYLOAD_NAME), "wb") as f:
            f.write(OBU_PAYLOAD)
        console_env["OBJK_T_SUMS"] = os.path.join(manifest_dir, "SHA256SUMS")
        console_env["OBJK_T_ARCHIVE"] = os.path.join(manifest_dir, OBU_PAYLOAD_NAME)

        if os.path.exists(obu):
            console_env["OBJK_T_OBU"] = obu
            expected_line = "against " + console_env["OBJK_T_SUMS"]
            screen = console_screen('"%OBJK_T_OBU%" verify "%OBJK_T_ARCHIVE%" "%OBJK_T_SUMS%" & echo OBU_EXIT=%ERRORLEVEL%',
                                    console_env, expect=[expected_line], timeout=30)
            if screen is None:
                print("  [SKIP] console checks: no console could be created and read here")
                return
            cp, text = screen
            check("obu's message reads back from a code page 437 console as written",
                  cp == 437 and on_screen(expected_line) in on_screen(text),
                  f"cp={cp} screen={screen_tail(text)!r}")

        if os.path.exists(obd) and os.path.exists(obe):
            console_env["OBJK_T_OBD"] = obd
            console_env["OBJK_T_OBE"] = obe
            console_env["OBJK_T_COMMANDS"] = commands
            screen = console_screen('"%OBJK_T_OBD%" -bin "%OBJK_T_OBE%" -src_dir "%OBJK_T_ROOT%" < "%OBJK_T_COMMANDS%"',
                                    console_env, expect=[obe, UNI_TEXT], timeout=30)
            if screen is None:
                print("  [SKIP] console checks: no console could be created and read here")
                return
            cp, text = screen
            detail = f"cp={cp} screen={screen_tail(text)!r}"
            check("obd's banner reads back from a code page 437 console as written",
                  cp == 437 and on_screen(obe) in on_screen(text), detail)
            check("a debugged program's output reads back from a code page 437 console as written",
                  on_screen(UNI_TEXT) in on_screen(text), detail)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def check_unicode_tools(obc, bin_dir, lib_dir):
    """15. obu, obb and obn with non-ASCII names (see the module docstring)."""
    obu = os.path.join(bin_dir, "obu" + EXE)
    obb = os.path.join(bin_dir, "obb" + EXE)
    obn = os.path.join(lib_dir, "native", "misc", "obn" + EXE)
    scratch = tempfile.mkdtemp(prefix="objeck-unicode-tools-")
    try:
        root = os.path.join(scratch, UNI_DIR)
        os.makedirs(root)
        bare = {k: v for k, v in os.environ.items() if k != "OBJECK_LIB_PATH"}

        # ---- obu verify, run from and given non-ASCII paths
        if os.path.exists(obu):
            uni_bin = os.path.join(root, "bin_é")
            manifest_dir = os.path.join(root, "manifeste_ü_日本")
            os.makedirs(uni_bin)
            os.makedirs(manifest_dir)
            shutil.copy2(obu, uni_bin)
            copy_runtime_dlls(bin_dir, uni_bin)
            for name in ("SHA256SUMS", "SHA256SUMS.minisig"):
                shutil.copy2(os.path.join(OBU_FIXTURES, name), manifest_dir)
            archive = os.path.join(manifest_dir, OBU_PAYLOAD_NAME)
            with open(archive, "wb") as f:
                f.write(OBU_PAYLOAD)
            sums = os.path.join(manifest_dir, "SHA256SUMS")
            rc, out, err = run([os.path.join(uni_bin, os.path.basename(obu)), "verify", archive, sums],
                               env=bare, cwd=scratch)
            text = (out + err).decode("utf-8", errors="replace")
            check("obu verifies an archive and a signed manifest named by non-ASCII paths",
                  rc == 0 and "Verified " + OBU_PAYLOAD_NAME in text, f"rc={rc} out={text[-300:]!r}")
            check("obu names the non-ASCII manifest path as written", sums in text, f"out={text[-300:]!r}")
        else:
            print(f"  [SKIP] obu checks: no {obu}")

        # ---- obb packages a program; the packaged obn runs it
        if not (os.path.exists(obb) and os.path.exists(obn)):
            print(f"  [SKIP] obb/obn checks: need {obb} and {obn}")
            return

        # a toolchain directory as obb expects one: bin, lib (with the launcher
        # in native/misc), readme.html and LICENSE
        tool_dir = os.path.join(root, "outils_ñ")
        tool_bin = os.path.join(tool_dir, "bin")
        tool_lib = os.path.join(tool_dir, "lib")
        tool_misc = os.path.join(tool_lib, "native", "misc")
        os.makedirs(tool_bin)
        os.makedirs(tool_misc)
        shutil.copy2(os.path.join(bin_dir, "obr" + EXE), tool_bin)
        copy_runtime_dlls(bin_dir, tool_bin)
        for entry in os.listdir(lib_dir):
            if entry.endswith(".obl") or entry in ("configobjk.ini", "cacert.pem"):
                shutil.copy2(os.path.join(lib_dir, entry), tool_lib)
        shutil.copy2(obn, tool_misc)
        prop = os.path.join(lib_dir, "native", "misc", "config.prop")
        if os.path.exists(prop):
            shutil.copy2(prop, tool_misc)
        else:
            open(os.path.join(tool_misc, "config.prop"), "w").close()
        for name in ("readme.html", "LICENSE"):
            open(os.path.join(tool_dir, name), "w").close()

        # the program, compiled in an ASCII directory (obc is section 14's) and
        # moved to its non-ASCII name
        app_obe = os.path.join(root, "appli_é.obe")
        ascii_src = os.path.join(scratch, "fixture.obs")
        ascii_obe = os.path.join(scratch, "fixture.obe")
        shutil.copy2(os.path.join(SCRIPT_DIR, "vm_unicode_args_env.obs"), ascii_src)
        ascii_env = dict(bare)
        ascii_env["OBJECK_LIB_PATH"] = lib_dir + os.sep
        run([obc, "-src", ascii_src, "-dest", ascii_obe], env=ascii_env, cwd=bin_dir)
        if not os.path.exists(ascii_obe):
            check("the obb fixture compiles", False, "obc produced no .obe")
            return
        shutil.move(ascii_obe, app_obe)

        apps = []
        for label, name, flags, env in (
                ("-tool_dir", "appli_日本_🙂", ["-tool_dir", tool_dir], bare),
                ("OBJECK_LIB_PATH", "appli_ü", [], dict(bare, OBJECK_LIB_PATH=tool_lib))):
            rc, out, err = run([obb, "-src_file", app_obe, "-to_dir", root, "-to_name", name] + flags,
                               env=env, cwd=scratch)
            app_exe = os.path.join(root, name, name + EXE)
            check(f"obb packages a non-ASCII .obe into a non-ASCII application (toolchain by {label})",
                  rc == 0 and os.path.exists(app_exe) and
                  os.path.exists(os.path.join(root, name, "app", "app.obe")),
                  f"rc={rc} out={(out + err).decode('utf-8', errors='replace')[-300:]!r}")
            if os.path.exists(app_exe):
                apps.append(app_exe)

        if not apps:
            return

        # the packaged launcher, started from another directory: a non-ASCII
        # argument, an argument with a space (the child command), and the
        # environment, which it passes on with its own PATH and OBJECK_LIB_PATH
        child_script = os.path.join(scratch, "check_env.py")
        with open(child_script, "w", encoding="utf-8") as f:
            f.write(UNI_CHILD)
        run_env = dict(bare)
        run_env[UNI_GET_NAME] = UNI_VALUE
        # one argument with a space: the program runs it as a command line, and
        # unquoted, so neither path may have a space (cmd /c's quote rules)
        child_cmd = f"{sys.executable} {child_script}"
        has_child = " " not in sys.executable and " " not in child_script
        rc, out, err = run([apps[0], UNI_ARG] + ([child_cmd] if has_child else []), env=run_env, cwd=scratch)
        text = out.decode("utf-8", errors="replace")
        detail = f"rc={rc} out={text[-300:]!r} stderr={err.decode('utf-8', errors='replace')[-200:]!r}"
        check("the packaged launcher starts its program from another directory", rc == 0 and "arg" in text, detail)
        check("the packaged launcher passes a non-ASCII argument as written", "arg ok" in text, detail)
        check("the packaged launcher passes a non-ASCII variable as written", "env ok" in text, detail)
        if has_child:
            check("the packaged launcher passes an argument with a space as one argument",
                  "child env ok" in text and "command env ok" in text, detail)
        else:
            print("  [SKIP] launcher argument-with-a-space check: the Python path has a space")
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def check_unicode_names(obc, obr, bin_dir, lib_dir):
    """14. Non-ASCII names end to end (see the module docstring)."""
    scratch = tempfile.mkdtemp(prefix="objeck-unicode-")
    child_dir = tempfile.mkdtemp(prefix="objeck-unicode-child-")
    try:
        root = os.path.join(scratch, UNI_DIR)
        uni_bin = os.path.join(root, "bin_é")
        uni_lib = os.path.join(root, "lib_ñ_日本")
        os.makedirs(uni_bin)
        os.makedirs(uni_lib)

        # the tools, with the runtime DLLs they load on Windows (not the large
        # optional ones), and no lib beside them
        for tool in (obc, obr):
            shutil.copy2(tool, uni_bin)
        copy_runtime_dlls(bin_dir, uni_bin)
        uni_obc = os.path.join(uni_bin, os.path.basename(obc))
        uni_obr = os.path.join(uni_bin, os.path.basename(obr))

        # the libraries, their index and the native libraries
        for entry in os.listdir(lib_dir):
            path = os.path.join(lib_dir, entry)
            if entry.endswith(".obl") or entry in ("configobjk.ini", "cacert.pem"):
                shutil.copy2(path, uni_lib)
        if os.path.isdir(os.path.join(lib_dir, "native")):
            shutil.copytree(os.path.join(lib_dir, "native"), os.path.join(uni_lib, "native"))

        bare = {k: v for k, v in os.environ.items() if k != "OBJECK_LIB_PATH"}
        uni_env = dict(bare)
        uni_env["OBJECK_LIB_PATH"] = uni_lib

        # obc: a source, a library path and a target, all named with non-ASCII text
        program_src = os.path.join(root, "programme_é.obs")
        program_obe = os.path.join(root, "programme_é.obe")
        native_src = os.path.join(root, "natif_ü.obs")
        native_obe = os.path.join(root, "natif_ü.obe")
        shutil.copy2(os.path.join(SCRIPT_DIR, "vm_unicode_args_env.obs"), program_src)
        shutil.copy2(os.path.join(SCRIPT_DIR, "vm_lib_path_native.obs"), native_src)

        rc, out, err = run([uni_obc, "-src", program_src, "-dest", program_obe], env=uni_env, cwd=uni_bin)
        check("obc compiles a non-ASCII source with a non-ASCII OBJECK_LIB_PATH into a non-ASCII target",
              rc == 0 and os.path.exists(program_obe),
              f"rc={rc} out={(out + err).decode(errors='replace')[-300:]!r}")
        rc, out, err = run([uni_obc, "-src", native_src, "-lib", "cipher", "-dest", native_obe],
                           env=uni_env, cwd=uni_bin)
        check("obc links a library from the non-ASCII library directory",
              rc == 0 and os.path.exists(native_obe),
              f"rc={rc} out={(out + err).decode(errors='replace')[-300:]!r}")

        # obr's checks do not depend on obc's: where obc failed, the programs
        # are compiled in an ASCII directory and copied to the non-ASCII names
        ascii_env = dict(bare)
        ascii_env["OBJECK_LIB_PATH"] = lib_dir + os.sep
        for src, obe, libs in ((program_src, program_obe, []), (native_src, native_obe, ["-lib", "cipher"])):
            if not os.path.exists(obe):
                ascii_src = os.path.join(child_dir, "fixture.obs")
                ascii_obe = os.path.join(child_dir, "fixture.obe")
                shutil.copy2(src, ascii_src)
                run([obc, "-src", ascii_src] + libs + ["-dest", ascii_obe], env=ascii_env, cwd=bin_dir)
                if os.path.exists(ascii_obe):
                    shutil.move(ascii_obe, obe)

        # obr: the native library loads from the non-ASCII library directory
        if os.path.exists(native_obe):
            rc, out, err = run([uni_obr, native_obe], env=uni_env, cwd=uni_bin)
            check("obr loads a native library from a non-ASCII OBJECK_LIB_PATH",
                  rc == 0 and b"native lib loaded" in out,
                  f"rc={rc} out={out[-120:]!r} stderr={err.decode(errors='replace')[-200:]!r}")
            rc, out, err = run([uni_obr, "--lib-path=" + uni_lib, native_obe], env=bare, cwd=uni_bin)
            check("obr loads a native library from a non-ASCII --lib-path",
                  rc == 0 and b"native lib loaded" in out,
                  f"rc={rc} out={out[-120:]!r} stderr={err.decode(errors='replace')[-200:]!r}")

        # the program: its argument, the environment both ways, and command
        # output with a temp directory whose path has a space
        if os.path.exists(program_obe):
            run_env = dict(uni_env)
            run_env[UNI_GET_NAME] = UNI_VALUE
            if os.name == "nt":
                spaced_tmp = os.path.join(scratch, "temp dir")
                os.makedirs(spaced_tmp)
                run_env["TMP"] = spaced_tmp
                run_env["TEMP"] = spaced_tmp

            child_script = os.path.join(child_dir, "check_env.py")
            with open(child_script, "w", encoding="utf-8") as f:
                f.write(UNI_CHILD)
            child_cmd = f"{sys.executable} {child_script}"
            # unquoted, so neither path may have a space (cmd /c's quote rules)
            has_child = " " not in sys.executable and " " not in child_script

            args = [UNI_ARG] + ([child_cmd] if has_child else [])
            rc, out, err = run([uni_obr, program_obe] + args, env=run_env, cwd=uni_bin)
            text = out.decode(errors="replace")
            detail = f"rc={rc} out={text[-300:]!r} stderr={err.decode(errors='replace')[-200:]!r}"
            check("the program's non-ASCII argument arrives as written", "arg ok" in text, detail)
            check("a non-ASCII variable set for obr reads back as written", "env ok" in text, detail)
            what = "with the temp directory on a path with a space" if os.name == "nt" else "through its temp file"
            check(f"CommandOutput returns the command's output {what}", "command output ok" in text, detail)
            if has_child:
                check("a variable with a non-ASCII value the program sets reaches a child process as written",
                      "child env ok" in text, detail)
                check("a variable with a non-ASCII value passed with CommandOutput reaches the command as written",
                      "command env ok" in text, detail)
            else:
                print("  [SKIP] child-process variable checks: the Python path has a space")
    finally:
        shutil.rmtree(scratch, ignore_errors=True)
        shutil.rmtree(child_dir, ignore_errors=True)


def check_binary_stdio_utf8(obc, obr, env, bin_dir):
    """13. --objeck-stdio=binary writes UTF-8 bytes.

    On Windows, binary mode put stdout in _O_BINARY and wide output then went
    out as each wchar_t's two bytes: every program run that way printed
    UTF-16LE, including the LSP's framed replies over stdio, which no client
    could read ('C\\0o\\0n\\0...'). Strings, numbers, characters and Bools all
    go through the same stream, so each is checked. POSIX ignores the flag and
    must print the same bytes.
    """
    work = tempfile.mkdtemp(prefix="objk-stdio-")
    try:
        src = os.path.join(work, "stdio_utf8.obs")
        with open(src, "w", encoding="utf-8") as fh:
            fh.write("class StdioUtf8 {\n  function : Main(args : String[]) ~ Nil {\n"
                     "    \"héllo \U0001F600 \"->Print();\n    42->Print();\n"
                     "    ' '->Print();\n    1.5->Print();\n    ' '->Print();\n"
                     "    true->PrintLine();\n  }\n}\n")
        obe = os.path.join(work, "stdio_utf8.obe")
        rc, out, err = run([obc, "-src", src, "-dest", obe], env=env, cwd=bin_dir)
        check("binary-stdio fixture compiles", rc == 0 and os.path.exists(obe), err.decode(errors="replace")[-300:])
        if rc != 0:
            return

        want = "héllo \U0001F600 42 1.5 true".encode("utf-8")
        for label, flags, extra in (("--objeck-stdio=binary", ["--objeck-stdio=binary"], {}),
                                    ("OBJECK_STDIO=binary", [], {"OBJECK_STDIO": "binary"})):
            rc, out, err = run([obr] + flags + [obe], env=dict(env, **extra), cwd=bin_dir)
            check(f"{label}: output is UTF-8 bytes, not UTF-16",
                  rc == 0 and out.rstrip(b"\r\n") == want and b"\x00" not in out,
                  f"rc={rc} out={out[:80]!r}")
    finally:
        shutil.rmtree(work, ignore_errors=True)


# The method names vm_trace_fn_param_format.obs must unwind with, innermost
# first: every parameter kind the formatter handles, including function types
# nested one and two levels deep and a function type returning one.
TRACE_EXPECTED_NAMES = [
    "P1->Crash(a:Int, b:Float[], c:System.String, d:(Int)~Int, e:((Int)~Int, Int)~Int, f:Char[,], "
    "g:(Int)~(Int)~Int, h:(((Int)~Int)~Int, Int)~Int)",
    "TraceFnParamFormat->Main(a:System.String[])",
]


def check_trace_signatures(obc, obr, env, bin_dir):
    # ---- 12. stack-trace method names read like the source ------------------------
    # MethodFormatter counted every "m.(" in the whole signature and skipped that
    # many '~', so a function-typed parameter swallowed the parameters after it,
    # and a one-dimensional array in the middle of a list printed as "[,]". The
    # regression runner cannot see stderr text; the names are compared here.
    src = os.path.join(SCRIPT_DIR, "vm_trace_fn_param_format.obs")
    for opt in ("s0", "s3"):
        obe = os.path.join(SCRIPT_DIR, f"vm_trace_fn_param_format_{opt}.obe")
        rc, out, err = run([obc, "-src", src, "-opt", opt, "-dest", obe], env=env, cwd=bin_dir)
        check(f"trace-signature fixture compiles (-opt {opt})", rc == 0 and os.path.exists(obe),
              (out + err).decode(errors="replace")[-300:])
        if rc != 0:
            continue
        for label, flags in (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"])):
            rc, out, err = run([obr] + flags + [obe], env=env, cwd=bin_dir)
            text = err.decode(errors="replace")
            names = re.findall(r"name='([^']*)'", text)
            check(f"the unwinding lines name each method as its source declares it (-opt {opt}, {label})",
                  rc != 0 and b"after" not in out and "Unwinding local stack" in text
                  and names == TRACE_EXPECTED_NAMES,
                  f"rc={rc} names={names!r}")


CALL_DEPTH_LINE = ">>> call stack bounds have been exceeded! <<<"


def check_gc_threshold_scales(obc, obr, env, bin_dir):
    # ---- 17. a heap threshold given with --gc-threshold scales with the live heap -----
    for name in ("gc_fixed_threshold_scales", "gc_heap_sizing"):
        src = os.path.join(SCRIPT_DIR, name + ".obs")
        dest = os.path.join(SCRIPT_DIR, name + ".obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check(f"{name} compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc != 0:
            continue
        for threshold in ("64k", "1m"):
            for label, flags in (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"])):
                rc, out, err = run([obr, "--gc-threshold=" + threshold] + flags + [dest], env=env, cwd=bin_dir)
                text = err.decode(errors="replace")
                check(f"{name} passes under --gc-threshold={threshold} ({label})",
                      rc == 0 and out.startswith(b"PASS:"),
                      f"rc={rc} out={out[-240:]!r} stderr={text[-240:]!r}")
                if name == "gc_fixed_threshold_scales":
                    # the fixture checks its own bound; this names the count when it fails
                    m = re.search(r"majors=(\d+)", text)
                    check(f"{name} reports a bounded major count under --gc-threshold={threshold} ({label})",
                          m is not None and int(m.group(1)) <= 200, f"stderr={text[-240:]!r}")


def build_callback_library(out_dir, name="libobjk_callback_test", defines=(), source=None):
    """Builds native_callback/callback_lib.cpp, or the file 'source', as <out_dir>/<name>,
    with -D<define> for each of defines.

    Returns (path, None) on success, (None, reason) when no C++ compiler is
    available (a skip), and raises RuntimeError when one is and the build fails.
    """
    repo = os.path.dirname(os.path.dirname(SCRIPT_DIR))
    src = source or os.path.join(SCRIPT_DIR, "native_callback", "callback_lib.cpp")
    if os.name == "nt":
        import platform
        vswhere = os.path.join(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"),
                               "Microsoft Visual Studio", "Installer", "vswhere.exe")
        if not os.path.exists(vswhere):
            return None, "no vswhere.exe"
        p = subprocess.run([vswhere, "-latest", "-products", "*", "-property", "installationPath"],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        install = p.stdout.decode(errors="replace").strip().splitlines()
        vcvarsall = os.path.join(install[0], "VC", "Auxiliary", "Build", "vcvarsall.bat") if install else ""
        if not vcvarsall or not os.path.exists(vcvarsall):
            return None, "no Visual C++ toolset"
        target = "arm64" if platform.machine().upper() in ("ARM64", "AARCH64") else "x64"
        out = os.path.join(out_dir, name + ".dll")
        script = os.path.join(out_dir, "build_" + name + ".cmd")
        # lib_api.h includes the VM's headers, which include zlib's (in the tree) and
        # mbedTLS's (vcpkg's, as for the VM). The tree's zlib has to come first
        # (core/build/vcpkg.props). CI's test jobs name the headers in INCLUDE instead.
        include_dirs = [os.path.join(repo, "core", "lib", "zlib", "win")]
        for root in (os.environ.get("VCPKG_ROOT"), r"C:\vcpkg",
                     os.path.join(os.environ.get("USERPROFILE", ""), "vcpkg")):
            include = os.path.join(root or "", "installed", target + "-windows", "include")
            # Visual Studio's own vcpkg sets VCPKG_ROOT and usually holds nothing
            if root and os.path.exists(os.path.join(include, "mbedtls", "build_info.h")):
                include_dirs.append(include)
                break
        with open(script, "w") as f:
            f.write("@echo off\r\n")
            f.write(f'call "{vcvarsall}" {target} >nul\r\n')
            f.write(f'cd /d "{out_dir}"\r\n')
            f.write(f'cl /nologo /LD /EHsc /O2 /std:c++17 /DWIN32 /DNDEBUG /D_CONSOLE {" ".join("/D" + d for d in defines)} '
                    + "".join(f'/I "{d}" ' for d in include_dirs) +
                    f'"{src}" /Fe:{name}.dll\r\n')
        p = subprocess.run(["cmd", "/c", script], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    else:
        cxx = shutil.which("c++") or shutil.which("g++") or shutil.which("clang++")
        if not cxx:
            return None, "no C++ compiler"
        ext = ".dylib" if sys.platform == "darwin" else ".so"
        out = os.path.join(out_dir, name + ext)
        cmd = [cxx, "-std=c++23", "-O2", "-fPIC", "-shared"] + ["-D" + d for d in defines] + ["-o", out, src]
        if sys.platform == "darwin":
            cmd[1:1] = ["-undefined", "dynamic_lookup"]
            # lib_api.h includes the VM's headers, which include mbedtls's
            includes = []
            if os.environ.get("OBJECK_DEPS"):
                includes.append(os.path.join(os.environ["OBJECK_DEPS"], "macos-bundle", "mbedtls", "include"))
            brew = shutil.which("brew")
            if brew:
                b = subprocess.run([brew, "--prefix"], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                includes.append(os.path.join(b.stdout.decode().strip(), "include"))
            includes += ["/opt/homebrew/include", "/usr/local/include"]
            for inc in includes:
                if os.path.isdir(inc):
                    cmd.insert(1, "-I" + inc)
        p = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if p.returncode != 0 or not os.path.exists(out):
        raise RuntimeError(p.stdout.decode(errors="replace")[-1500:])
    return out, None


def header_abi_version():
    """APITOOLS_ABI_VERSION of core/vm/lib_api.h"""
    with open(os.path.join(SCRIPT_DIR, "..", "..", "core", "vm", "lib_api.h"), encoding="utf-8") as f:
        return int(re.search(r"#define\s+APITOOLS_ABI_VERSION\s+\(\(size_t\)(\d+)\)", f.read()).group(1))


def check_native_abi_declaration(obc, obr, env, bin_dir):
    # ---- 33. a native library's optional ABI declaration is verified on load ----------
    # A library that exports objk_lib_abi (lib_api.h) is refused when it needs a newer
    # VMContext than the VM provides or comes from another toolchain version, with a
    # message naming both sides; a matching one, and one with no export at all (every
    # library shipped today), load as before.
    root = os.path.dirname(os.path.dirname(SCRIPT_DIR))
    ver_num = int(re.search(r"#define\s+VER_NUM\s+(\d+)", open(os.path.join(root, "core", "shared", "version.h")).read()).group(1))
    abi_ver = header_abi_version()
    scratch = tempfile.mkdtemp(prefix="objeck-abi-")
    try:
        native_dir = os.path.join(scratch, "lib", "native")
        os.makedirs(native_dir)
        variants = [
            ("libobjk_abi_none", [], True, None),
            ("libobjk_abi_ok", ["OBJK_TEST_ABI_VERSION=%d" % abi_ver, "OBJK_TEST_TOOLCHAIN=%d" % ver_num], True, None),
            # built with the header of the release before: loads, and its own helpers check less
            ("libobjk_abi_older", ["OBJK_TEST_ABI_VERSION=%d" % (abi_ver - 1), "OBJK_TEST_TOOLCHAIN=%d" % ver_num], True, None),
            ("libobjk_abi_newer", ["OBJK_TEST_ABI_VERSION=%d" % (abi_ver + 1), "OBJK_TEST_TOOLCHAIN=%d" % ver_num], False,
             "ABI version %d" % (abi_ver + 1)),
            ("libobjk_abi_toolchain", ["OBJK_TEST_ABI_VERSION=%d" % abi_ver, "OBJK_TEST_TOOLCHAIN=%d" % (ver_num - 1)], False,
             "toolchain %d" % (ver_num - 1)),
        ]
        for name, defines, _, _ in variants:
            try:
                lib, reason = build_callback_library(native_dir, name, defines)
            except RuntimeError as e:
                check("the ABI test library %s builds" % name, False, str(e))
                return
            if not lib:
                print(f"  [SKIP] native ABI declaration: {reason}")
                return

        src = os.path.join(SCRIPT_DIR, "native_callback", "vm_native_abi.obs")
        dest = os.path.join(scratch, "vm_native_abi.obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check("native ABI fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc != 0:
            return
        lib_flag = "--lib-path=" + os.path.join(scratch, "lib")
        for name, _, accepted, wanted in variants:
            rc, out, err = run([obr, lib_flag, dest, name], env=env, cwd=bin_dir)
            text = err.decode(errors="replace")
            detail = f"rc={rc} out={out[-160:]!r} stderr={text[-400:]!r}"
            if accepted:
                check(f"{name}: loads (exit 0, IsLoaded true)", rc == 0 and out.strip().endswith(b"loaded true"), detail)
            else:
                check(f"{name}: refused with a non-zero exit, nothing loaded", rc != 0 and b"loaded" not in out, detail)
                check(f"{name}: the message names the library, both versions and what to do",
                      "incompatible" in text and name in text and wanted in text and
                      ("ABI version %d" % abi_ver) in text and ("toolchain %d" % ver_num) in text and "rebuild" in text, detail)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def check_native_library_name(obc, obr, env, bin_dir):
    # ---- 33b. a native library is loaded by a name, not by a path ---------------------
    message = "Invalid native library name"
    scratch = tempfile.mkdtemp(prefix="objeck-name-")
    try:
        # the same library in the directory, below it and beside it: each path does name a file
        native_dir = os.path.join(scratch, "lib", "native")
        os.makedirs(native_dir)
        try:
            lib, reason = build_callback_library(native_dir, "lib_foo")
        except RuntimeError as e:
            check("the library name test library builds", False, str(e))
            return
        if not lib:
            print(f"  [SKIP] native library name: {reason}")
            return
        ext = os.path.splitext(lib)[1]
        for place in (os.path.join(native_dir, "sub"), os.path.join(scratch, "lib")):
            os.makedirs(place, exist_ok=True)
            shutil.copy(lib, os.path.join(place, "lib_foo" + ext))
        for name in ("libobjk_foo", "foo.v2"):
            shutil.copy(lib, os.path.join(native_dir, name + ext))

        dest = os.path.join(scratch, "vm_native_name.obe")
        rc, out, err = run([obc, "-src", os.path.join(SCRIPT_DIR, "native_callback", "vm_native_name.obs"), "-dest", dest], env=env, cwd=bin_dir)
        check("native library name fixture compiles", rc == 0 and os.path.exists(dest), (out + err).decode(errors="replace")[-300:])
        if rc != 0:
            return
        lib_flag = "--lib-path=" + os.path.join(scratch, "lib")
        for label, flags in (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"])):
            for name in ("lib_foo", "libobjk_foo", "foo.v2"):
                rc, out, err = run([obr, lib_flag] + flags + [dest, name], env=env, cwd=bin_dir)
                check(f"the native library '{name}' loads ({label})", rc == 0 and b"loaded true" in out and b"still running" in out,
                      f"rc={rc} out={out[-160:]!r} stderr={err[-300:]!r}")
            for name in ("../lib_foo", "..\\lib_foo", "sub/lib_foo", "sub\\lib_foo", "./lib_foo", "/lib_foo", "..", "lib..foo",
                         os.path.join(native_dir, "lib_foo")):
                rc, out, err = run([obr, lib_flag] + flags + [dest, name], env=env, cwd=bin_dir)
                text = err.decode(errors="replace")
                check(f"the native library name '{os.path.basename(name) if os.path.isabs(name) and len(name) > 12 else name}' is a runtime error ({label})",
                      rc == 1 and message in text and b"loaded" not in out and b"still running" not in out,
                      f"rc={rc} out={out[-160:]!r} stderr={text[-300:]!r}")
                rc, out, err = run([obr, lib_flag] + flags + [dest, name, "guarded"], env=env, cwd=bin_dir)
                check(f"and one a ?-> recovers ({label})", rc == 0 and b"recovered: " + message.encode() in out and b"still running" in out and b"loaded" not in out,
                      f"rc={rc} out={out[-200:]!r} stderr={err[-300:]!r}")
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def check_native_teardown_output(obc, obr, env, bin_dir):
    # ---- 49. output survives a native library that ends the process in its teardown ---
    scratch = tempfile.mkdtemp(prefix="objeck-teardown-")
    try:
        native_dir = os.path.join(scratch, "lib", "native")
        os.makedirs(native_dir)
        try:
            lib, reason = build_callback_library(native_dir)
        except RuntimeError as e:
            check("the teardown test library builds", False, str(e))
            return
        if not lib:
            print(f"  [SKIP] output through a library's teardown: {reason}")
            return

        src = os.path.join(SCRIPT_DIR, "native_callback", "vm_native_teardown.obs")
        dest = os.path.join(scratch, "vm_native_teardown.obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check("native teardown fixture compiles", rc == 0 and os.path.exists(dest), (out + err).decode(errors="replace")[-300:])
        if rc != 0:
            return

        lines = ["before"] + ["line %d" % i for i in range(2000)] + ["end"]
        lib_flag = "--lib-path=" + os.path.join(scratch, "lib")
        for label, flags in (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"])):
            for mode, what in (("unarmed", "with a well-behaved library"),
                               ("return", "when Main returns and a library then ends the process"),
                               ("exit", "when Runtime->Exit is called and a library then ends the process")):
                rc, out, err = run([obr, lib_flag] + flags + [dest, mode], env=env, cwd=bin_dir)
                got = out.decode(errors="replace").split()
                got = " ".join(got)
                check(f"every printed line reaches a pipe {what} ({label})",
                      rc == 0 and got == " ".join(lines),
                      f"rc={rc} bytes={len(out)} tail={out[-80:]!r} stderr={err[-300:]!r}")
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def check_native_callback_depth(obc, obr, env, bin_dir):
    # ---- 18. a native library's call back into Objeck is bounded ---------------------
    scratch = tempfile.mkdtemp(prefix="objeck-callback-")
    try:
        native_dir = os.path.join(scratch, "lib", "native")
        os.makedirs(native_dir)
        try:
            lib, reason = build_callback_library(native_dir)
        except RuntimeError as e:
            check("the callback test library builds", False, str(e))
            return
        if not lib:
            print(f"  [SKIP] native callback depth: {reason}")
            return
        check("the callback test library builds", True)

        src = os.path.join(SCRIPT_DIR, "native_callback", "vm_native_callback_depth.obs")
        dest = os.path.join(scratch, "vm_native_callback_depth.obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check("native callback fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc != 0:
            return

        lib_flag = "--lib-path=" + os.path.join(scratch, "lib")
        # the VMContext a library is handed names its version and size, so a
        # library built against a newer lib_api.h can tell what an older VM lacks
        rc, out, err = run([obr, lib_flag, dest, "abi"], env=env, cwd=bin_dir)
        check("a native library reads the header's abi_version from VMContext and a struct_size covering its header",
              rc == 0 and out.strip().endswith(b"abi %d 1" % header_abi_version()),
              f"rc={rc} out={out[-160:]!r} stderr={err[-300:]!r}")

        # every helper that reads or writes an argument, with an object of every class
        arguments = os.path.join(scratch, "vm_native_argument.obe")
        rc, out, err = run([obc, "-src", os.path.join(SCRIPT_DIR, "native_callback", "vm_native_argument.obs"), "-dest", arguments], env=env, cwd=bin_dir)
        check("native argument fixture compiles", rc == 0 and os.path.exists(arguments), (out + err).decode(errors="replace")[-300:])
        for label, flags in (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"])) if rc == 0 else ():
            rc, out, err = run([obr, lib_flag] + flags + [arguments, "libobjk_callback_test"], env=env, cwd=bin_dir, timeout=120)
            check(f"a native library's helpers read an argument of their own class and refuse any other ({label})",
                  rc == 0 and out.strip().endswith(b"arguments done, wrong 0"), f"rc={rc} out={out[-400:]!r} stderr={err[-300:]!r}")
            rc, out, err = run([obr, lib_flag] + flags + [arguments, "libobjk_callback_test", "fatal"], env=env, cwd=bin_dir, timeout=120)
            check(f"an argument of the wrong class ends a program that does not recover ({label})",
                  rc == 1 and b"still running" not in out and
                  b"Invalid argument 2 of a native library function: 'System.IntRef' where a 'System.String' is expected" in err,
                  f"rc={rc} out={out[-200:]!r} stderr={err[-300:]!r}")

        for label, flags in (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"])):
            rc, out, err = run([obr, lib_flag] + flags + [dest, "300"], env=env, cwd=bin_dir)
            check(f"a bounded recursion through a native callback runs 300 deep ({label})",
                  rc == 0 and out.strip().endswith(b"reached 300"),
                  f"rc={rc} out={out[-160:]!r} stderr={err[-300:]!r}")

            rc, out, err = run([obr, lib_flag] + flags + [dest, "guarded"], env=env, cwd=bin_dir, timeout=300)
            check(f"runaways through a native callback recover in a try block, on two threads ({label})",
                  rc == 0 and b"FAIL" not in out and out.count(b"PASS:") == 10 and b"guarded: done" in out,
                  f"rc={rc} out={out[-400:]!r} stderr={err[-300:]!r}")

            rc, out, err = run([obr, lib_flag] + flags + [dest, "0"], env=env, cwd=bin_dir, timeout=300)
            text = err.decode(errors="replace")
            lines = [l.strip() for l in text.splitlines() if "call stack bounds" in l]
            detail = f"rc={rc} lines={lines!r} out={out[-160:]!r} stderr={text[-300:]!r}"
            check(f"an unguarded runaway through a native callback ends with the call-stack line ({label})",
                  lines == [CALL_DEPTH_LINE] and b"reached" not in out, detail)
            check(f"it exits 1, not by a signal ({label})", rc == 1, detail)
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def check_native_example(obc, obr, env, bin_dir):
    # ---- 48. the worked example of a native library builds and runs -------------------
    # programs/examples/native is what docs/native_interface.md tells a reader to copy
    folder = os.path.abspath(os.path.join(SCRIPT_DIR, "..", "examples", "native"))
    scratch = tempfile.mkdtemp(prefix="objeck-example-")
    try:
        native_dir = os.path.join(scratch, "lib", "native")
        os.makedirs(native_dir)
        try:
            lib, reason = build_callback_library(native_dir, "libobjk_example",
                                                 source=os.path.join(folder, "example_lib.cpp"))
        except RuntimeError as e:
            check("the example native library builds", False, str(e))
            return
        if not lib:
            print(f"  [SKIP] native library example: {reason}")
            return
        check("the example native library builds", True)

        dest = os.path.join(scratch, "example.obe")
        rc, out, err = run([obc, "-src", os.path.join(folder, "example.obs"), "-dest", dest], env=env, cwd=bin_dir)
        check("the example program compiles", rc == 0 and os.path.exists(dest), (out + err).decode(errors="replace")[-300:])
        if rc != 0:
            return
        lib_flag = "--lib-path=" + os.path.join(scratch, "lib")
        for label, flags in (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"])):
            rc, out, err = run([obr, lib_flag] + flags + [dest], env=env, cwd=bin_dir)
            check(f"the example program passes with its library ({label})",
                  rc == 0 and b"FAIL" not in out and out.strip().endswith(b"PASS: native example"),
                  f"rc={rc} out={out[-400:]!r} stderr={err[-300:]!r}")
    finally:
        shutil.rmtree(scratch, ignore_errors=True)


def smaps_entries(pid):
    """The process's mappings: (size_kb, anon_huge_kb, vmflags, path) each."""
    entries = []
    current = None
    with open(f"/proc/{pid}/smaps") as f:
        for line in f:
            if re.match(r"^[0-9a-f]+-[0-9a-f]+ ", line):
                parts = line.split()
                current = {"path": parts[5] if len(parts) > 5 else "", "size": 0, "huge": 0, "flags": ""}
                entries.append(current)
            elif current is not None:
                key, _, value = line.partition(":")
                if key == "Size":
                    current["size"] = int(value.split()[0])
                elif key == "AnonHugePages":
                    current["huge"] = int(value.split()[0])
                elif key == "VmFlags":
                    current["flags"] = value.split()
    return entries


def check_thread_stack_pages(obc, obr, env, bin_dir):
    # ---- 19. no transparent huge pages on VM thread stacks (Linux) ---------------------
    if not sys.platform.startswith("linux"):
        return
    src = os.path.join(SCRIPT_DIR, "vm_thread_stack_pages.obs")
    dest = os.path.join(SCRIPT_DIR, "vm_thread_stack_pages.obe")
    rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
    check("thread stack fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return

    threads = 100
    stack_kb = 8192    # NativeThreadStackBytes() at the default call depth
    for label, flags in (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"])):
        p = subprocess.Popen([obr] + flags + [dest, str(threads), "4000"], cwd=bin_dir, env=env,
                             stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            started = p.stdout.readline()
            entries = smaps_entries(p.pid) if started.startswith(b"started") else []
            rest, err = p.communicate(timeout=120)
        except Exception as e:
            p.kill()
            p.communicate()
            check(f"thread stacks inspected ({label})", False, repr(e))
            continue
        # A stack's mapping is its size, or a little more where the kernel merged
        # it with an adjacent mapping carrying the same flags -- a thread's
        # committed call stack, which is marked the same way (measured: 95 of
        # 100 at 8,192 kB and 5 at 8,224 kB). A guard page sits between stacks.
        stacks = [e for e in entries
                  if not e["path"] and "wr" in e["flags"] and stack_kb <= e["size"] < stack_kb + 2048]
        flagged = [e for e in stacks if "nh" in e["flags"]]
        huge = sum(e["huge"] for e in stacks)
        detail = (f"rc={p.returncode} started={started!r} {stack_kb} kB anonymous mappings={len(stacks)} "
                  f"with nh={len(flagged)} AnonHugePages={huge} kB stderr={err[-200:]!r}")
        check(f"each of {threads} thread stacks is marked no-huge-page ({label})",
              p.returncode == 0 and len(flagged) >= threads, detail)
        check(f"the thread stacks hold no huge page ({label})", len(stacks) >= threads and huge == 0, detail)


def check_conditionals_compiled(obc, obr, env, bin_dir):
    # ---- 20. Float and function-reference conditionals are compiled ------------------
    src = os.path.join(SCRIPT_DIR, "jit_conditional_value_types.obs")
    dest = os.path.join(SCRIPT_DIR, "jit_conditional_value_types.obe")
    rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
    check("conditional fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return

    report_env = dict(env)
    report_env["OBJECK_JIT_REPORT"] = "1"
    rc, out, err = run([obr, "--jit=1", dest], env=report_env, cwd=bin_dir, timeout=300)
    text = err.decode(errors="replace")
    check("the conditional fixture passes with every method compiled",
          rc == 0 and b"PASS: all Float and function-reference conditionals" in out,
          f"rc={rc} out={out[-200:]!r} stderr={text[-300:]!r}")
    # not Apply, PickFunc or PickNested: they build capturing lambdas, and ARM64
    # leaves any method with NEW_FUNC_INST to the interpreter
    for method in ("SumTernary:f*,l*,", "Pick:l,f,f,", "Fill:l*,f**,", "ChooseFunc:l,m.(i,)~i,m.(i,)~i,",
                   "ApplyChosen:l,l,m.(i,)~i,m.(i,)~i,i,"):
        line = f"[jit] JitConditionalValueTypes:{method}: compiled"
        report = [l for l in text.splitlines() if f"JitConditionalValueTypes:{method}:" in l]
        check(f"JitConditionalValueTypes:{method} is compiled", line in text, f"report={report!r}")


def check_float_limits_compiled(obc, obr, env, bin_dir):
    # ---- 21. Float->NaN/Inf/NegInf are compiled ---------------------------------------
    src = os.path.join(SCRIPT_DIR, "jit_float_limits.obs")
    dest = os.path.join(SCRIPT_DIR, "jit_float_limits.obe")
    rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
    check("float limits fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return

    report_env = dict(env)
    report_env["OBJECK_JIT_REPORT"] = "1"
    rc, jit_out, err = run([obr, "--jit=1", dest], env=report_env, cwd=bin_dir, timeout=300)
    text = err.decode(errors="replace")
    check("the float limits fixture passes compiled",
          rc == 0 and b"PASS: Float->NaN/Inf/NegInf in compiled methods" in jit_out,
          f"rc={rc} out={jit_out[-300:]!r} stderr={text[-300:]!r}")
    rc, off_out, err = run([obr, "--jit=off", dest], env=env, cwd=bin_dir, timeout=300)
    check("the float limits fixture passes interpreted", rc == 0, f"rc={rc} out={off_out[-300:]!r}")
    check("the float limits fixture prints the same bits compiled and interpreted",
          jit_out == off_out, f"jit={jit_out[-400:]!r} off={off_out[-400:]!r}")
    for method in ("Limits:i,", "Nearest:f*,f,", "MinMax:f*,f,", "Compares:f,f,",
                   "Arith:f,f,f,f,", "Pressure:f*,f,"):
        line = f"[jit] JitFloatLimits:{method}: compiled"
        report = [l for l in text.splitlines() if f"JitFloatLimits:{method}:" in l]
        check(f"JitFloatLimits:{method} is compiled", line in text, f"report={report!r}")


def check_array_index_registers(obc, obr, env, bin_dir):
    # ---- 22. multi-dimensional array accesses give their index registers back --------
    src = os.path.join(SCRIPT_DIR, "jit_array_index_registers.obs")
    dest = os.path.join(SCRIPT_DIR, "jit_array_index_registers.obe")
    rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
    check("array index fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return

    report_env = dict(env)
    report_env["OBJECK_JIT_REPORT"] = "1"
    rc, jit_out, err = run([obr, "--jit=1", dest], env=report_env, cwd=bin_dir, timeout=300)
    text = err.decode(errors="replace")
    check("the array index fixture passes compiled",
          rc == 0 and b"PASS: multi-dimensional array accesses in compiled loops" in jit_out,
          f"rc={rc} out={jit_out[-300:]!r} stderr={text[-300:]!r}")
    rc, off_out, err = run([obr, "--jit=off", dest], env=env, cwd=bin_dir, timeout=300)
    check("the array index fixture passes interpreted", rc == 0, f"rc={rc} out={off_out[-300:]!r}")
    check("the array index fixture prints the same bits compiled and interpreted",
          jit_out == off_out, f"jit={jit_out[-400:]!r} off={off_out[-400:]!r}")
    for method in ("Mahalanobis:f**,i,i,f*,f**,", "Adam:f**,f**,f*,f*,i,f**,f**,f*,f*,f,l,", "Cube:f***,"):
        line = f"[jit] JitArrayIndexRegisters:{method}: compiled"
        report = [l for l in text.splitlines() if f"JitArrayIndexRegisters:{method}:" in l]
        check(f"JitArrayIndexRegisters:{method} is compiled", line in text, f"report={report!r}")
    leaks = [l for l in text.splitlines() if "JitArrayIndexRegisters:" in l and "out of balance" in l]
    check("no JitArrayIndexRegisters method leaks a register", not leaks, f"report={leaks!r}")


def check_trap_register_pressure(obc, obr, env, bin_dir):
    # ---- 32. a call whose arguments fill most of the register pool still compiles ---
    src = os.path.join(SCRIPT_DIR, "jit_trap_register_pressure.obs")
    dest = os.path.join(SCRIPT_DIR, "jit_trap_register_pressure.obe")
    rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
    check("trap register pressure fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return

    pass_line = b"PASS: array literals compile and read back"
    report_env = dict(env)
    report_env["OBJECK_JIT_REPORT"] = "1"
    rc, jit_out, err = run([obr, "--jit=1", dest], env=report_env, cwd=bin_dir, timeout=300)
    text = err.decode(errors="replace")
    check("the trap register pressure fixture passes compiled", rc == 0 and pass_line in jit_out,
          f"rc={rc} out={jit_out[-300:]!r} stderr={text[-300:]!r}")
    rc, off_out, err = run([obr, "--jit=off", dest], env=env, cwd=bin_dir, timeout=300)
    check("the trap register pressure fixture passes interpreted", rc == 0 and pass_line in off_out,
          f"rc={rc} out={off_out[-300:]!r}")
    check("the trap register pressure fixture prints the same compiled and interpreted",
          jit_out == off_out, f"jit={jit_out[-400:]!r} off={off_out[-400:]!r}")
    # the ARM64 JIT is a separate file and keeps its own limits
    if platform.machine().upper() in ("AMD64", "X86_64"):
        for method in ("L5:i,", "L6:i,", "Mixed:i,o.System.String,"):
            line = f"[jit] JitTrapRegisterPressure:{method}: compiled"
            report = [l for l in text.splitlines() if f"JitTrapRegisterPressure:{method}:" in l]
            check(f"JitTrapRegisterPressure:{method} is compiled", line in text, f"report={report!r}")


def check_cpu_count_affinity(obc, obr, env, bin_dir):
    # ---- runtime.cpu.count follows the CPUs the process may use ---------------------
    src = os.path.join(SCRIPT_DIR, "cpu_count_affinity.obs")
    dest = os.path.join(SCRIPT_DIR, "cpu_count_affinity.obe")
    rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
    check("cpu_count_affinity compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return

    def cpus(extra_env=None, prefix=None):
        run_env = dict(env)
        run_env.pop("OBJECK_CPU_COUNT", None)
        run_env.update(extra_env or {})
        rc, out, err = run((prefix or []) + [obr, dest], env=run_env, cwd=bin_dir, timeout=120)
        match = re.search(rb"cpus=(\d+)", out)
        return (int(match.group(1)) if rc == 0 and match else None), out

    machine = os.cpu_count() or 1
    plain, out = cpus()
    check("runtime.cpu.count is between 1 and the machine's CPUs", plain is not None and 1 <= plain <= machine,
          f"got {plain} of {machine}: {out[-200:]!r}")
    forced, out = cpus({"OBJECK_CPU_COUNT": "3"})
    check("OBJECK_CPU_COUNT=3 sets runtime.cpu.count to 3", forced == 3, f"got {forced}: {out[-200:]!r}")
    # the affinity mask is what a Slurm cpuset or taskset narrows
    if sys.platform.startswith("linux") and shutil.which("taskset"):
        one, out = cpus(prefix=["taskset", "-c", "0"])
        check("one CPU in the affinity mask gives runtime.cpu.count 1", one == 1, f"got {one}: {out[-200:]!r}")
        if machine >= 3:
            two, out = cpus(prefix=["taskset", "-c", "0,1"])
            check("two CPUs in the affinity mask give runtime.cpu.count 2", two == 2, f"got {two}: {out[-200:]!r}")


def check_jit_off_interprets_native(obc, obr, env, bin_dir):
    # ---- 23. --jit=off compiles nothing, `native` methods included -------------------
    src = os.path.join(SCRIPT_DIR, "jit_off_interprets_native.obs")
    dest = os.path.join(SCRIPT_DIR, "jit_off_interprets_native.obe")
    rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
    check("jit-off fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return

    report_env = dict(env)
    report_env.pop("OBJECK_JIT_DISABLE", None)
    report_env["OBJECK_JIT_REPORT"] = "1"
    disable_env = dict(report_env)
    disable_env["OBJECK_JIT_DISABLE"] = "1"
    pass_line = b"PASS: native methods ran"

    rc, on_out, err = run([obr, dest], env=report_env, cwd=bin_dir)
    text = err.decode(errors="replace")
    check("the jit-off fixture passes with the JIT on", rc == 0 and pass_line in on_out,
          f"rc={rc} out={on_out[-200:]!r} stderr={text[-300:]!r}")
    # the positive control: without it a report that never fires would pass below
    for method in ("Sum:i*,", "Scale:f,i,"):
        line = f"[jit] JitOffInterpretsNative:{method}: compiled"
        check(f"JitOffInterpretsNative:{method} is compiled with the JIT on", line in text,
              f"report={[l for l in text.splitlines() if 'JitOffInterpretsNative:' in l]!r}")

    for label, cmd, run_env in (("--jit=off", [obr, "--jit=off", dest], report_env),
                                ("OBJECK_JIT_DISABLE=1", [obr, dest], disable_env)):
        rc, off_out, err = run(cmd, env=run_env, cwd=bin_dir)
        text = err.decode(errors="replace")
        compiled = [l for l in text.splitlines() if l.startswith("[jit] ")]
        check(f"the jit-off fixture passes under {label}", rc == 0 and pass_line in off_out,
              f"rc={rc} out={off_out[-200:]!r} stderr={text[-300:]!r}")
        check(f"nothing is compiled under {label}, native methods included", not compiled,
              f"report={compiled[:8]!r}")
        check(f"the jit-off fixture prints the same under {label} as with the JIT on",
              off_out == on_out, f"off={off_out[-300:]!r} on={on_out[-300:]!r}")


def check_dynamic_call_threshold(obc, obr, env, bin_dir):
    # ---- 36. a dynamic call is compiled on its callee's own count ---------------------
    report_env = dict(env)
    for name in ("OBJECK_JIT_DISABLE", "OBJECK_JIT_THRESHOLD"):
        report_env.pop(name, None)
    report_env["OBJECK_JIT_REPORT"] = "1"

    dest = compile_fixture(obc, "jit_dynamic_call_threshold", env, bin_dir)
    if dest:
        rc, out, err = run([obr, dest], env=report_env, cwd=bin_dir)
        text = err.decode(errors="replace")
        prefix = "[jit] JitDynamicCallThreshold:"
        lines = [l for l in text.splitlines() if l.startswith(prefix)]
        check("the dynamic-call fixture passes", rc == 0 and b"PASS: calls through one dynamic site" in out,
              f"rc={rc} out={out[-200:]!r} stderr={text[-300:]!r}")
        # the controls: the site's method and the first callee are refused, a hot callee compiles
        check("the method holding the dynamic call site stays interpreted",
              any(l.startswith(prefix + "Apply:") and "not compiled" in l for l in lines), f"report={lines!r}")
        check("the callee the JIT refuses is refused",
              any(l.startswith(prefix + "Refused:") and "not compiled" in l for l in lines), f"report={lines!r}")
        check("a function called 24 times through the site is compiled",
              any(l.startswith(prefix + "Often:") and l.endswith(": compiled") for l in lines), f"report={lines!r}")
        check("a function called once through the site, after the refused one, is not compiled",
              not any(l.startswith(prefix + "Once:") for l in lines), f"report={lines!r}")

    # A class with 1010 methods: its method id 1003 is INT_TYPE, the return-type operand of
    # a function-value call that returns an Int. The call whose argument words equal that
    # class's id (whatever the linker made it: every count from 1 to 48 has a site) then
    # carries the same two operands as a direct call to that method would.
    methods, widths = 1010, 48
    src_lines = ["class Big {"]
    for i in range(methods):
        # a loop: compiled on its first call, and not folded into the caller by obc
        src_lines.append(f"\tfunction : M{i}(v : Int) ~ Int {{ t := v; for(k := 0; k < 2; k += 1;) {{ t += {i}; }}; return t; }}")
    src_lines += ["\tfunction : Warm() ~ Int {", "\t\ttotal := 0;"]
    src_lines += [f"\t\ttotal += M{i}(1);" for i in range(methods)]
    src_lines += ["\t\treturn total;", "\t}", "}", "class DynSites {"]
    for w in range(1, widths + 1):
        params = ", ".join(f"a{k} : Int" for k in range(w))
        types = ", ".join("Int" for _ in range(w))
        args = ", ".join("1" for _ in range(w))
        src_lines.append(f"\tfunction : T{w}({params}) ~ Int {{ return {w}; }}")
        src_lines.append(f"\tfunction : S{w}(f : ({types}) ~ Int) ~ Int {{ return f({args}); }}")
    src_lines += ["\tfunction : Main(args : String[]) ~ Nil {", "\t\twarm := Big->Warm();", "\t\ttotal := 0;"]
    for w in range(1, widths + 1):
        types = ", ".join("Int" for _ in range(w))
        src_lines.append(f"\t\ttotal += S{w}(DynSites->T{w}({types}) ~ Int);")
    src_lines += ['\t\t"PASS: warm={$warm} total={$total}"->PrintLine();', "\t}", "}"]

    work = tempfile.mkdtemp(prefix="objk-dyn-")
    try:
        src = os.path.join(work, "dyn_sites.obs")
        with open(src, "w", encoding="utf-8", newline="\n") as fh:
            fh.write("\n".join(src_lines) + "\n")
        big = os.path.join(work, "dyn_sites.obe")
        rc, out, err = run([obc, "-src", src, "-dest", big], env=env, cwd=bin_dir)
        check("the 1010-method program compiles", rc == 0 and os.path.exists(big), err.decode(errors="replace")[-300:])
        if rc != 0:
            return
        rc, out, err = run([obr, big], env=report_env, cwd=bin_dir)
        text = err.decode(errors="replace")
        expected = f"PASS: warm={methods + sum(2 * i for i in range(methods))} total={sum(range(1, widths + 1))}".encode()
        check("the 1010-method program passes", rc == 0 and expected in out, f"rc={rc} out={out[-200:]!r} stderr={text[-300:]!r}")
        compiled = [l for l in text.splitlines() if l.startswith("[jit] ") and l.endswith(": compiled")]
        # the control: the method whose ids equal a site's operands did compile
        check("the 1010-method class's method 1003 is compiled",
              any(l.startswith("[jit] Big:M1003:") for l in compiled), f"compiled={len(compiled)}")
        once = [l for l in compiled if l.startswith("[jit] DynSites:T")]
        check("no function called once through a dynamic site is compiled", not once, f"report={once!r}")
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_virtual_table_memory(obc, obr, env, bin_dir):
    # ---- 37. the virtual-call table of a class is linear in its entries ----------------
    count = 6000
    src_lines = ["class Wide {", "\tNew() {", "\t}"]
    src_lines += [f"\tmethod : virtual : public : M{i}() ~ Int;" for i in range(count)]
    src_lines += ["}", "class Impl from Wide {", "\tNew() {", "\t\tParent();", "\t}"]
    src_lines += [f"\tmethod : public : M{i}() ~ Int {{ return {i}; }}" for i in range(count)]
    src_lines += ["}", "class VirtualMany {", "\tfunction : Touch(b : Wide) ~ Int {", "\t\ttotal := 0;"]
    src_lines += [f"\t\ttotal += b->M{i}();" for i in range(count)]
    src_lines += ["\t\treturn total;", "\t}", "\tfunction : Main(args : String[]) ~ Nil {",
                  "\t\tb : Wide := Impl->New();", "\t\ttotal := 0;",
                  # twice: the second pass finds every entry the first one added
                  "\t\tif(args->Size() > 0) {", "\t\t\ttotal += Touch(b);", "\t\t\ttotal += Touch(b);", "\t\t};",
                  '\t\t"PASS: total={$total}"->PrintLine();', "\t}", "}"]

    stats_env = dict(env)
    stats_env["OBJECK_GC_STATS"] = "1"

    def peak_of(err):
        found = re.search(rb"^\[gc-stats\] .*\bpeak_rss_bytes=(\d+)", err, re.M)
        return int(found.group(1)) if found else None

    work = tempfile.mkdtemp(prefix="objk-virt-")
    try:
        src = os.path.join(work, "virtual_many.obs")
        with open(src, "w", encoding="utf-8", newline="\n") as fh:
            fh.write("\n".join(src_lines) + "\n")
        dest = os.path.join(work, "virtual_many.obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check("the 6000-declaration program compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc != 0:
            return
        expected = f"PASS: total={2 * sum(range(count))}".encode()
        limit = 32 * 1024 * 1024
        for label, flags in (("default", []), ("--jit=off", ["--jit=off"])):
            rc, out, err = run([obr] + flags + [dest], env=stats_env, cwd=bin_dir)
            idle = peak_of(err)
            check(f"the 6000-declaration program runs with no virtual call ({label})",
                  rc == 0 and b"PASS: total=0" in out and idle is not None,
                  f"rc={rc} out={out[-200:]!r} stderr={err[-300:]!r}")
            rc, out, err = run([obr] + flags + [dest, "resolve"], env=stats_env, cwd=bin_dir)
            busy = peak_of(err)
            check(f"6000 virtual declarations resolve on one class, twice over ({label})",
                  rc == 0 and expected in out and busy is not None,
                  f"rc={rc} out={out[-200:]!r} stderr={err[-300:]!r}")
            if idle is not None and busy is not None:
                check(f"and the table they fill costs under 32 MB of peak resident memory ({label}: "
                      f"{busy // 1024} KB against {idle // 1024} KB with no call)",
                      busy - idle < limit, f"idle={idle} busy={busy}")
    finally:
        shutil.rmtree(work, ignore_errors=True)


def thread_fault_registry_left(err):
    # ("records", "handles") from the test hook's line, or None when it is not there
    found = re.search(rb"^\[thread-faults\] records=(\d+) handles=(\d+)", err, re.M)
    return (int(found.group(1)), int(found.group(2))) if found else None


def check_thread_fault_registry(obc, obr, env, bin_dir):
    # ---- 38. the thread-fault registry is bounded by the threads that can be joined ----
    stats_env = dict(env)
    stats_env["OBJECK_THREAD_FAULT_STATS"] = "1"

    dest = compile_fixture(obc, "thread_fault_registry", env, bin_dir)
    if dest:
        # the control: without the variable the VM prints no such line
        rc, out, err = run([obr, dest, "abandoned", "2"], env=env, cwd=bin_dir)
        check("no registry line without OBJECK_THREAD_FAULT_STATS (control)",
              rc == 0 and thread_fault_registry_left(err) is None, f"rc={rc} stderr={err[-200:]!r}")
        for scenario, count, want in (("abandoned", 200, (0, 0)), ("unjoined", 2000, (0, 0)), ("plain", 2000, (0, 0))):
            rc, out, err = run([obr, dest, scenario, str(count)], env=stats_env, cwd=bin_dir, timeout=300)
            left = thread_fault_registry_left(err)
            check(f"thread_fault_registry {scenario} x {count} passes its own checks",
                  rc == 0 and f"PASS: {scenario} x {count}".encode() in out and left is not None,
                  f"rc={rc} out={out[-200:]!r} stderr={err[-200:]!r}")
            if left is not None:
                check(f"{scenario} x {count} leaves nothing in the registry (records={left[0]} handles={left[1]})",
                      left == want, f"left={left}")

        # faulted and never joined: the newest 4096 records are kept
        for count, want, dropped in ((100, (98, 98), 0), (10000, (4095, 4095), 5904)):
            rc, out, err = run([obr, dest, "capped", str(count)], env=stats_env, cwd=bin_dir, timeout=600)
            left = thread_fault_registry_left(err)
            said = re.search(rb"^\[thread-faults\] (\d+) unjoined worker faults dropped \(cap 4096\)", err, re.M)
            check(f"capped x {count}: the newest, the oldest and an unfaulted worker each report what they should",
                  rc == 0 and f"PASS: capped x {count}".encode() in out and left is not None,
                  f"rc={rc} out={out[-200:]!r}")
            if left is not None:
                check(f"capped x {count} leaves {want[0]} records (records={left[0]} handles={left[1]})",
                      left == want, f"left={left}")
            peak = re.search(rb"^\[thread-faults\] records=.* peak=(\d+)", err, re.M)
            check(f"capped x {count}: never more than {min(count, 4096)} records waited at once "
                  f"(peak={peak.group(1).decode() if peak else None})",
                  peak is not None and int(peak.group(1)) == min(count, 4096), f"stderr tail={err[-200:]!r}")
            check(f"capped x {count}: {dropped} dropped faults are " + ("counted on stderr" if dropped else "not mentioned"),
                  (int(said.group(1)) == dropped) if said else dropped == 0, f"line={said.group(0) if said else None!r}")

        # peak resident memory per unjoined thread, isolation off
        rss_env = dict(stats_env)
        rss_env["OBJECK_GC_STATS"] = "1"
        peaks = {}
        for count in (500, 4000):
            rc, out, err = run([obr, dest, "plain", str(count)], env=rss_env, cwd=bin_dir, timeout=300)
            found = re.search(rb"^\[gc-stats\] .*\bpeak_rss_bytes=(\d+)", err, re.M)
            peaks[count] = int(found.group(1)) if rc == 0 and found else None
        check("plain x 500 and x 4000 run and report a peak resident size", None not in peaks.values(), f"peaks={peaks}")
        if None not in peaks.values():
            each = (peaks[4000] - peaks[500]) / 3500.0
            check(f"an unjoined thread costs under 32 KB of peak resident memory ({each / 1024:.1f} KB each)",
                  each < 32 * 1024, f"peaks={peaks}")

    dest = compile_fixture(obc, "thread_fault_join_many", env, bin_dir)
    if dest:
        rc, out, err = run([obr, dest], env=stats_env, cwd=bin_dir, timeout=600)
        peak = re.search(rb"^\[thread-faults\] records=.* peak=(\d+)", err, re.M)
        check("thread_fault_join_many passes with the registry report on",
              rc == 0 and b"thread_fault_join_many: all checks passed" in out, f"rc={rc} out={out[-300:]!r}")
        check(f"and never more than 4096 records waited at once (peak={peak.group(1).decode() if peak else None})",
              peak is not None and int(peak.group(1)) == 4096, f"stderr tail={err[-200:]!r}")

    dest = compile_fixture(obc, "thread_restart_join", env, bin_dir)
    if dest:
        for label, flags in (("default", []), ("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"])):
            rc, out, err = run([obr] + flags + [dest], env=stats_env, cwd=bin_dir, timeout=300)
            left = thread_fault_registry_left(err)
            check(f"thread_restart_join passes ({label})",
                  rc == 0 and b"thread_restart_join: all checks passed" in out and left is not None,
                  f"rc={rc} out={out[-300:]!r}")
            if left is not None:
                check(f"and leaves nothing in the registry ({label}: records={left[0]} handles={left[1]})",
                      left == (0, 0), f"left={left}")


def jit_compile_race_source(pairs, body):
    out = ["use System.Concurrency;", "", "class Pairs {"]
    for i in range(pairs):
        # the callee: `native`, so obc does not fold it into its caller and the JIT
        # compiles it on its first call
        out.append(f"\tfunction : native : Leaf{i}(v : Int) ~ Int {{")
        out.append("\t\tt := v;")
        out.append("\t\tfor(k := 0; k < 3; k += 1;) {")
        out += [f"\t\t\tt := (t * 17 + {j + i}) % 1000003;" for j in range(16)]
        out += ["\t\t};", "\t\treturn t;", "\t}"]
        # the caller: a loop (compiled on its first call), a long body (the compile takes
        # a while), and a call of the callee that its first call does not take
        out.append(f"\tfunction : Caller{i}(v : Int) ~ Int {{")
        out.append("\t\tt := v;")
        out.append("\t\tfor(k := 0; k < 2; k += 1;) {")
        out += [f"\t\t\tt := (t * 31 + {j + i}) % 1000003;" for j in range(body)]
        out += ["\t\t};", f"\t\tif(v > 0) {{ t += Leaf{i}(v); }};", "\t\treturn t;", "\t}"]
    out.append("}")
    # the second thread compiles Leaf i as soon as the main thread has said it is about to
    # call, and so compile, Caller i
    out += ["class Side from Thread {", "\t@at : Int[];", "\t@total : Int;", "\tNew(at : Int[]) {",
            "\t\tParent(\"side\");", "\t\t@at := at;", "\t\t@total := 0;", "\t}",
            "\tmethod : public : Total() ~ Int {", "\t\treturn @total;", "\t}",
            "\tmethod : public : Run(param : System.Base) ~ Nil {", "\t\tat := @at;", "\t\ttotal := 0;"]
    for i in range(pairs):
        out.append(f"\t\twhile(at[0] < {i + 1}) {{ }};")
        out.append(f"\t\ttotal := (total + Pairs->Leaf{i}(1)) % 1000003;")
    out += ["\t\t@total := total;", "\t}", "}"]
    out += ["class CompileRace {", "\tfunction : Main(args : String[]) ~ Nil {",
            "\t\tat := Int->New[1];", "\t\tside := Side->New(at);", "\t\tside->Execute(Nil);",
            "\t\tThread->Sleep(20);", "\t\tfirst := 0;"]
    for i in range(pairs):
        out.append(f"\t\tat[0] := {i + 1};")
        out.append(f"\t\tfirst := (first + Pairs->Caller{i}(0)) % 1000003;")
    out += ["\t\tside->Join();", "\t\tsecond := 0;"]
    out += [f"\t\tsecond := (second + Pairs->Caller{i}(1)) % 1000003;" for i in range(pairs)]
    out += ["\t\tleaves := side->Total();",
            '\t\t"PASS: first={$first} second={$second} leaves={$leaves}"->PrintLine();', "\t}", "}"]
    return "\n".join(out) + "\n"


def check_jit_compile_race(obc, obr, env, bin_dir):
    # ---- 39. a caller and its callee compiled at once by two threads -------------------
    pairs, body, mod = 24, 1500, 1000003

    def leaf(i, v):
        t = v
        for _ in range(3):
            for j in range(16):
                t = (t * 17 + j + i) % mod
        return t

    def caller(i, v):
        t = v
        for _ in range(2):
            for j in range(body):
                t = (t * 31 + j + i) % mod
        return t + (leaf(i, v) if v > 0 else 0)

    expected = "PASS: first={} second={} leaves={}".format(
        sum(caller(i, 0) for i in range(pairs)) % mod, sum(caller(i, 1) for i in range(pairs)) % mod,
        sum(leaf(i, 1) for i in range(pairs)) % mod).encode()

    race_env = dict(env)
    for name in ("OBJECK_JIT_DISABLE", "OBJECK_JIT_THRESHOLD"):
        race_env.pop(name, None)
    work = tempfile.mkdtemp(prefix="objk-race-")
    try:
        src = os.path.join(work, "compile_race.obs")
        with open(src, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(jit_compile_race_source(pairs, body))
        dest = os.path.join(work, "compile_race.obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir, timeout=300)
        check("the caller/callee compile race program compiles", rc == 0 and os.path.exists(dest),
              err.decode(errors="replace")[-300:])
        if rc != 0:
            return
        for label, flags in (("default", []), ("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"])):
            rc, out, err = run([obr] + flags + [dest], env=race_env, cwd=bin_dir, timeout=600)
            check(f"callers and callees compiled together compute the right values ({label})",
                  expected in out and (rc == 0 or b"ThreadSanitizer" in err),
                  f"rc={rc} out={out[-200:]!r} expected={expected!r}")
            # only a ThreadSanitizer build prints these; the two access stacks are the first
            # two blocks of a report
            text = err.decode(errors="replace")
            reports = re.findall(r"WARNING: ThreadSanitizer: data race.*?SUMMARY: ThreadSanitizer[^\n]*", text, re.S)
            unsynchronised = 0
            for report in reports:
                stacks = "\n".join(b for b in report.split("\n\n") if re.search(r"^\s*(Previous )?(read|write|Read|Write) of size", b, re.M))
                if "PatchCallSites" in stacks and re.search(r"Jit(Amd64|Arm64)::|JitCompiler::HasLoop|RefMap|ref_map_detail", stacks):
                    unsynchronised += 1
            if reports or label == "default":
                check(f"no call-site patch races a compiling backend ({label}: {len(reports)} ThreadSanitizer report(s), "
                      f"{unsynchronised} of them between PatchCallSites and a compile)", unsynchronised == 0,
                      f"reports={len(reports)}")
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_dynamic_site_unwritten(obc, obr, env, bin_dir):
    # ---- 40. a dynamic call site is never written to ----------------------------------
    dest = compile_fixture(obc, "jit_dynamic_call_shared_site", env, bin_dir)
    if not dest:
        return
    verify_env = dict(env)
    for name in ("OBJECK_JIT_DISABLE", "OBJECK_JIT_THRESHOLD"):
        verify_env.pop(name, None)
    verify_env["OBJECK_JIT_PATCH_VERIFY"] = "1"
    verify_env["OBJECK_JIT_REPORT"] = "1"
    for label, flags in (("default", []), ("--jit=1", ["--jit=1"])):
        rc, out, err = run([obr] + flags + [dest], env=verify_env, cwd=bin_dir)
        text = err.decode(errors="replace")
        check(f"two threads through one dynamic site leave it unwritten (OBJECK_JIT_PATCH_VERIFY=1, {label})",
              rc == 0 and b"PASS: two threads through one dynamic call site" in out and "Internal error" not in text,
              f"rc={rc} out={out[-200:]!r} stderr={[l for l in text.splitlines() if 'Internal error' in l]!r}")
        # The controls, from a run with the threads one after the other (two threads printing
        # the report at once run their lines together): all sixteen callees were refused and
        # the compilable one was compiled.
        rc, out, err = run([obr] + flags + [dest, "serial"], env=verify_env, cwd=bin_dir)
        lines = err.decode(errors="replace").splitlines()
        refused = [l for l in lines if re.match(r"\[jit\] Site:[RS]\d:i,: not compiled", l)]
        check(f"sixteen functions are refused and the compilable one is compiled ({label})",
              rc == 0 and len(refused) == 16 and "[jit] Site:Often:i,: compiled" in lines,
              f"rc={rc} refused={len(refused)} often={[l for l in lines if 'Often' in l][:3]!r}")


def check_refused_site_marks(obc, obr, env, bin_dir):
    # ---- 41. a direct call site's "refused" mark is stored by one thread at a time -----
    dest = compile_fixture(obc, "jit_refused_site_threads", env, bin_dir)
    if not dest:
        return
    verify_env = dict(env)
    for name in ("OBJECK_JIT_DISABLE", "OBJECK_JIT_THRESHOLD"):
        verify_env.pop(name, None)
    verify_env["OBJECK_JIT_PATCH_VERIFY"] = "1"
    want = b"PASS: four threads through 48 direct call sites of refused callees"
    for label, flags in (("default", []), ("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"])):
        rc, out, err = run([obr] + flags + [dest], env=verify_env, cwd=bin_dir, timeout=600)
        text = err.decode(errors="replace")
        check(f"four threads through 48 sites of refused callees compute the right values ({label})",
              want in out and "Internal error" not in text and (rc == 0 or "ThreadSanitizer" in text),
              f"rc={rc} out={out[-200:]!r} stderr={[l for l in text.splitlines() if 'Internal error' in l]!r}")
        # Only a ThreadSanitizer build prints these. The two access stacks are the first two
        # blocks of a report; both being writes through the setter is two marks racing.
        reports = re.findall(r"WARNING: ThreadSanitizer: data race.*?SUMMARY: ThreadSanitizer[^\n]*", text, re.S)
        both_stores = 0
        for report in reports:
            stacks = [b for b in report.split("\n\n") if re.search(r"^\s*(Previous )?(read|write|Read|Write) of size", b, re.M)]
            if len(stacks) >= 2 and all(re.search(r"^\s*(Previous )?[Ww]rite of size", b, re.M) and "SetOperand3" in b
                                         for b in stacks[:2]):
                both_stores += 1
        if reports or label == "default":
            check(f"no two threads store one site's mark at once ({label}: {len(reports)} ThreadSanitizer report(s), "
                  f"{both_stores} of them between two stores of the mark)", both_stores == 0, f"reports={len(reports)}")

    # the control: the callees really are refused, so the sites really are marked (the threads
    # one after the other: threads printing the report at once run their lines together)
    report_env = dict(verify_env)
    report_env["OBJECK_JIT_REPORT"] = "1"
    rc, out, err = run([obr, dest, "serial"], env=report_env, cwd=bin_dir, timeout=600)
    refused = set(re.findall(r"\[jit\] Refused:(R\d+):i,: not compiled", err.decode(errors="replace")))
    check(f"the JIT refuses the 48 callees (control: {len(refused)} reported)", want in out and len(refused) == 48,
          f"rc={rc} refused={len(refused)}")


def check_thread_restart_unjoined(obc, obr, env, bin_dir):
    # ---- 42. a Thread started again without a Join gives its earlier thread back -------
    dest = compile_fixture(obc, "thread_restart_unjoined", env, bin_dir)
    if not dest:
        return
    stats_env = dict(env)
    stats_env["OBJECK_THREAD_FAULT_STATS"] = "1"

    def counts(err):
        found = re.search(rb"^\[thread-faults\] .*\brestarted=(\d+) reclaimed=(\d+)", err, re.M)
        return (int(found.group(1)), int(found.group(2))) if found else None

    runs = [(300, label, flags) for label, flags in (("default", []), ("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"]))]
    runs.append((2000, "default", []))
    for count, label, flags in runs:
        rc, out, err = run([obr] + flags + [dest, str(count)], env=stats_env, cwd=bin_dir, timeout=600)
        got = counts(err)
        check(f"{count} restarts of one Thread object without a Join pass their own checks ({label})",
              rc == 0 and f"PASS: {count} restarts of one Thread object without a Join".encode() in out,
              f"rc={rc} out={out[-300:]!r} stderr={err[-200:]!r}")
        # the program's 8 warm-up runs and its count, less the first run of each object
        want = (count + 6, count + 6)
        check(f"and every earlier thread is let go of ({label}: restarted={got[0] if got else None} "
              f"reclaimed={got[1] if got else None})", got == want, f"got={got} want={want}")
        # what was given back, not what was counted: the process's memory mappings (Linux)
        maps = re.search(rb"^mappings: (\d+) before, (\d+) after", err, re.M)
        if sys.platform.startswith("linux"):
            grew = int(maps.group(2)) - int(maps.group(1)) if maps else None
            check(f"and the threads' stacks went with them ({label}: {grew} more mappings after {count} restarts)",
                  grew is not None and grew * 2 < count, f"stderr={err[-200:]!r}")


def check_line_feed_mark_after_close(obc, obr, env, bin_dir):
    # ---- 43. a closed stream leaves no line-feed mark for the next one -----------------
    src = os.path.join(SCRIPT_DIR, "line_feed_mark_after_close.obs")
    dest = os.path.join(SCRIPT_DIR, "line_feed_mark_after_close.obe")
    rc, out, err = run([obc, "-src", src, "-lib", "cipher,collect,xml,json,net", "-dest", dest], env=env, cwd=bin_dir)
    check("line_feed_mark_after_close compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return
    want = b"PASS: a stream closed under a finishing line read leaves no mark for the next stream"

    def held_run(flags, stage, fault):
        # one run with the reader held in the gap by the handshake; (rc, out, the handle the
        # reader held, the handle the second stream was opened with, whether the gap was reached)
        with tempfile.TemporaryDirectory() as scratch:
            run_env = dict(env)
            run_env["OBJECK_NATIVE_TEST_DIR"] = scratch
            run_env["OBJECK_NATIVE_TEST_PAUSE"] = "line-end-before-mark=8000"
            if fault:
                run_env["OBJECK_NATIVE_TEST_FAULT"] = "line-end-mark-unchecked"
            rc, out, err = run([obr] + flags + [dest, stage, scratch], env=run_env, cwd=bin_dir, timeout=120)
            held = opened = None
            reached = os.path.join(scratch, "line-end-before-mark.reached")
            if os.path.exists(reached):
                with open(reached) as fh:
                    held = fh.read().strip()
            notes = os.path.join(scratch, "notes.log")
            if os.path.exists(notes):
                with open(notes) as fh:
                    opens = [l.split()[1] for l in fh.read().splitlines() if l.startswith(stage + "-open ")]
                opened = opens[-1] if opens else None
            released = os.path.exists(os.path.join(scratch, "line-end-before-mark.release"))
            return rc, out, held, opened, released

    # The interleaving only means something when the second stream is given the number the
    # reader was holding, and that is the system's choice. On POSIX a closed descriptor is the
    # next one handed out; on Windows a closed socket or pipe handle usually is, not always (a
    # cloud windows-arm64 run: "340 then 180"). So reuse is not asserted of one run: the run is
    # made again, up to REUSE_ATTEMPTS times, until it happens, and the checks that depend on it
    # are made on that run.
    #
    # When it never happens the case is UNCOVERED: said on a line of its own and counted in the
    # script's last lines ("Uncovered: N"), which the release gate copies into its summary. It
    # used to be a [SKIP] line and nothing else, so a run in which no stream ever got the handle
    # passed with both must-fail controls never made, and looked like any other pass. On POSIX,
    # where the lowest free descriptor is the rule, a control that could not be made is a
    # failure: something other than the system's choice is wrong.
    REUSE_ATTEMPTS = 50
    reuse_log = []   # (stage, label, attempts, outcome)

    def held_or_simulated(flags, stage, fault):
        # OBJECK_FLAG_TEST_NO_REUSE=1 (for trying this section itself): every run is read as if
        # the second stream had been given another handle
        rc, out, held, opened, released = held_run(flags, stage, fault)
        if os.environ.get("OBJECK_FLAG_TEST_NO_REUSE") and opened is not None:
            opened = "not-" + opened
        return rc, out, held, opened, released

    for label, flags in (("default", []), ("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"])):
        for stage in ("tcp", "pipe"):
            (rc, out, held, opened, released), attempts, outcome = reuse_search(
                lambda: held_or_simulated(flags, stage, False), False, want, REUSE_ATTEMPTS)
            reuse_log.append((stage, label, attempts, outcome))
            check(f"a {stage} stream closed in the gap leaves the next one its leading LF ({label})",
                  rc == 0 and want in out, f"rc={rc} out={out[-300:]!r}")
            # the controls: the reader said it was in the gap and was let go only after the close
            # and the open, and the second stream got the number the reader was holding
            check(f"the reader was held in the gap until the second {stage} stream was open ({label})",
                  held is not None and released and b"FAIL: the reader is held" not in out, f"held={held} released={released}")
            if outcome == "reused":
                check(f"the second {stage} stream had the first one's handle, in run {attempts} ({label})", True)
            elif outcome == "no-reuse":
                uncover(f"the second {stage} stream never got the first one's handle in {attempts} runs "
                        f"({label}: last {held} then {opened}): the interleaving was made, the reuse it is about was not")
    # and the test can fail: the mark made by the number alone, as it was, loses the LF
    for stage in ("tcp", "pipe"):
        (rc, out, held, opened, released), attempts, outcome = reuse_search(
            lambda: held_or_simulated([], stage, True), True, want, REUSE_ATTEMPTS)
        reuse_log.append((stage, "fix left out", attempts, outcome))
        if outcome == "reused":
            check(f"with the fix left out the second {stage} stream reads X first (run {attempts}, handle {held})",
                  rc != 0 and b"first byte is its LF, 10 (got 88)" in out, f"rc={rc} out={out[-300:]!r}")
        elif outcome == "no-checkpoint":
            check(f"with the fix left out the {stage} run reaches the point where the reader is held (run {attempts})",
                  False, f"rc={rc} held={held} released={released} out={out[-300:]!r}")
        else:
            uncover(f"with the fix left out: the second {stage} stream never got the first one's handle in "
                    f"{attempts} runs, so the run that must fail was never made")
            if os.name != "nt":
                check(f"the must-fail run for {stage} can be made here (a closed descriptor is the next one handed out)",
                      False, f"last {held} then {opened}")
    reached = sum(1 for entry in reuse_log if entry[3] == "reused")
    print(f"  (handle reuse: reached in {reached} of {len(reuse_log)} cases, "
          f"after {', '.join(str(entry[2]) for entry in reuse_log)} run(s); {len(reuse_log) - reached} not)")

    # The search itself, on made-up runs: what it says when the handle is never reused, when a
    # run with the fix left out ends before the reader reports (which was counted as "no
    # reuse", a skip), and when reuse comes on a later run.
    held_ok = (0, want, "5", "9", True)
    never = reuse_search(lambda: held_ok, False, want, 4)
    check("the search reports no reuse after its last run, not a pass", never[1:] == (4, "no-reuse"), f"{never[1:]}")
    never = reuse_search(lambda: (0, want, "5", "9", True), True, want, 4)
    check("and the same for a run with the fix left out", never[1:] == (4, "no-reuse"), f"{never[1:]}")
    early = reuse_search(lambda: (1, b"", None, None, False), True, want, 4)
    check("a run with the fix left out that ends before the reader reports is not counted as no reuse",
          early[1:] == (1, "no-checkpoint"), f"{early[1:]}")
    early = reuse_search(lambda: (1, b"", "5", "5", False), True, want, 4)
    check("nor one whose reader was never let go, whatever handles it shows", early[1:] == (1, "no-checkpoint"), f"{early[1:]}")
    runs = iter([(0, want, "5", "9", True), (1, b"got 88", "5", "5", True)])
    later = reuse_search(lambda: next(runs), True, want, 4)
    check("reuse on the second run is found on the second run", later[1:] == (2, "reused"), f"{later[1:]}")
    broken = reuse_search(lambda: (1, b"FAIL", "5", "9", True), False, want, 4)
    check("with the fix in place a run that fails its own checks ends the search at once",
          broken[1:] == (1, "failed"), f"{broken[1:]}")


def reuse_search(runner, fault, want, attempts):
    """Runs runner() -- one held run of line_feed_mark_after_close: (rc, out, the handle the
    reader held, the handle the second stream was opened with, whether the reader was let go) --
    until the second stream has the handle the reader held. Returns (the last run, the runs
    made, outcome):
      "reused"         a run in which the handle was reused: the one to judge
      "no-reuse"       no such run in 'attempts' runs
      "failed"         with the fix in place, a run that failed its own checks: a failure
                       whatever the handles were
      "no-checkpoint"  with the fix left out, a run in which the reader never reported that
                       it was held, or was never let go: the run did not get as far as the
                       thing it is for, which is not the same as the handle not being reused
    """
    result = None
    for attempt in range(1, attempts + 1):
        result = runner()
        rc, out, held, opened, released = result
        if fault and (held is None or not released):
            return result, attempt, "no-checkpoint"
        if held is not None and held == opened:
            return result, attempt, "reused"
        if not fault and (rc != 0 or want not in out):
            return result, attempt, "failed"
    return result, attempts, "no-reuse"


def check_select_line_end(obc, obr, env, bin_dir):
    # ---- 45. the lone-LF polls are polls of a socket the LF has reached ----------------
    src = os.path.join(SCRIPT_DIR, "socket_line_cr_select.obs")
    dest = os.path.join(SCRIPT_DIR, "socket_line_cr_select.obe")
    rc, out, err = run([obc, "-src", src, "-lib", "cipher,collect,xml,json,net", "-dest", dest], env=env, cwd=bin_dir)
    check("socket_line_cr_select compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return
    rc, out, err = run([obr, dest, "tcp"], env=env, cwd=bin_dir, timeout=120)
    check("Select answers 0 for the LF of a finished line end, over TCP",
          rc == 0 and b"PASS: Select() answers for what a read would return" in out, f"rc={rc} out={out[-300:]!r}")
    first = out
    rc, out, err = run([obr, dest, "tcp"], env=env, cwd=bin_dir, timeout=120)
    check("and prints the same on a second run (what it measures goes to stderr)", out == first, f"out={out[-200:]!r}")
    # the control: Select asking the socket alone, as it did, answers 1 on every one of those
    # polls, so the LF was there when they were made
    fault_env = dict(env)
    fault_env["OBJECK_NATIVE_TEST_FAULT"] = "select-socket-only"
    rc, out, err = run([obr, dest, "tcp"], env=fault_env, cwd=bin_dir, timeout=120)
    check("with the fix left out every poll answers 1: the LF had arrived (10 of 10)",
          rc != 0 and b"FAIL: TCP lone-lf: Select answers 0 while only the LF has arrived" in out
          and b"TCP lone-lf: 10 of 10 polls answered 1" in err, f"rc={rc} out={out[-300:]!r} err={err[-200:]!r}")


def check_select_reader_race(obc, obr, env, bin_dir):
    # ---- 46. a poll held after it has seen the mark, and a read in the gap -------------
    src = os.path.join(SCRIPT_DIR, "socket_select_reader_race.obs")
    dest = os.path.join(SCRIPT_DIR, "socket_select_reader_race.obe")
    rc, out, err = run([obc, "-src", src, "-lib", "cipher,collect,xml,json,net", "-dest", dest], env=env, cwd=bin_dir)
    check("socket_select_reader_race compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return
    for label, flags in (("default", []), ("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"])):
        with tempfile.TemporaryDirectory() as scratch:
            run_env = dict(env)
            run_env["OBJECK_NATIVE_TEST_DIR"] = scratch
            run_env["OBJECK_NATIVE_TEST_PAUSE"] = "tcp-select-marked=5000"
            rc, out, err = run([obr] + flags + [dest, scratch], env=run_env, cwd=bin_dir, timeout=120)
            check(f"a read made while a poll is held after seeing the mark loses no byte ({label})",
                  rc == 0 and b"PASS: a poll and a read of one socket lose no byte" in out
                  and out.count(b"ok: order: the poll is held after it has seen the mark") == 1
                  and out.count(b"ok: drained: the poll is held after it has seen the mark") == 1,
                  f"rc={rc} out={out[-400:]!r} err={err[-200:]!r}")


class TlsRecordPeer:
    """A TLS 1.2 server over one accepted TCP connection whose bytes on the wire are this
    script's to decide: ssl.MemoryBIO holds the records, and they are sent whole, in part, or
    not at all. For check_tls_select_records."""

    def __init__(self, conn, cert, key):
        import ssl
        self.ssl = ssl
        self.conn = conn
        self.conn.settimeout(20)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.maximum_version = ssl.TLSVersion.TLSv1_2   # one write is one record, no tickets after the handshake
        context.load_cert_chain(cert, key)
        self.incoming = ssl.MemoryBIO()
        self.outgoing = ssl.MemoryBIO()
        self.tls = context.wrap_bio(self.incoming, self.outgoing, server_side=True)

    def flush(self):
        data = self.outgoing.read()
        if data:
            self.conn.sendall(data)

    def pump(self, call):
        # run a TLS call to its end, moving bytes between the BIOs and the socket
        while True:
            try:
                result = call()
                self.flush()
                return result
            except self.ssl.SSLWantReadError:
                self.flush()
                data = self.conn.recv(16384)
                if not data:
                    raise ConnectionError("the client closed the connection")
                self.incoming.write(data)

    def handshake(self):
        self.pump(self.tls.do_handshake)

    def read_line(self):
        line = b""
        while not line.endswith(b"\n"):
            line += self.pump(lambda: self.tls.read(1))
        return line

    def record(self, data):
        # the bytes of one record holding 'data', not sent
        self.outgoing.read()
        self.tls.write(data)
        return self.outgoing.read()

    def close_notify(self):
        # the bytes of a close_notify alert, not sent (unwrap wants the client's in return)
        self.outgoing.read()
        try:
            self.tls.unwrap()
        except self.ssl.SSLError:
            pass
        return self.outgoing.read()


def check_tls_select_records(obc, obr, env, bin_dir):
    # ---- 44. TLS Select answers for the session, not for bytes on the socket ----------
    import socket
    import threading
    src = os.path.join(SCRIPT_DIR, "tls_select_records.obs")
    dest = os.path.join(SCRIPT_DIR, "tls_select_records.obe")
    rc, out, err = run([obc, "-src", src, "-lib", "cipher,collect,xml,json,net", "-dest", dest], env=env, cwd=bin_dir)
    check("tls_select_records compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return
    with tempfile.TemporaryDirectory() as scratch:
        made = make_loopback_tls_cert(scratch)
        if not made:
            print("  [SKIP] TLS Select by records: no openssl command to make a certificate")
            return
        cert, key = made
        for jit in ("--jit=off", "--jit=1"):
            for scenario in ("close-notify", "partial-record", "pushback-byte"):
                with tempfile.TemporaryDirectory() as signal_dir:
                    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
                    listener.bind(("127.0.0.1", 0))
                    listener.listen(1)
                    served = []

                    def serve():
                        try:
                            conn, _ = listener.accept()
                            peer = TlsRecordPeer(conn, cert, key)
                            peer.handshake()
                            conn.sendall(peer.record(b"ready\r"))
                            peer.read_line()                       # the client's "ack"
                            if scenario == "close-notify":
                                conn.sendall(peer.close_notify())   # and the connection stays open
                            elif scenario == "partial-record":
                                conn.sendall(peer.record(b"\n"))
                                rest = peer.record(b"P")
                                conn.sendall(rest[:5])              # the record header, no more
                            else:
                                conn.sendall(peer.record(b"Q"))
                            with open(os.path.join(signal_dir, "sent"), "w") as fh:
                                fh.write("sent\n")
                            if scenario == "partial-record":
                                peer.read_line()                   # the client's "go", after its polls
                                conn.sendall(rest[5:])
                            # the connection is left open until the client has closed its end
                            conn.settimeout(20)
                            try:
                                while conn.recv(4096):
                                    pass
                            except OSError:
                                pass
                            conn.close()
                            served.append("ok")
                        except Exception as error:   # the client's result reports the failure
                            served.append(repr(error))

                    thread = threading.Thread(target=serve, daemon=True)
                    thread.start()
                    rc, out, err = run([obr, jit, dest, scenario, str(listener.getsockname()[1]), cert, signal_dir],
                                       env=env, cwd=SCRIPT_DIR, timeout=120)
                    thread.join(30)
                    listener.close()
                    check(f"TLS Select {jit}, {scenario}: ready exactly when a read would return",
                          rc == 0 and f"PASS: tls_select_records {scenario}".encode() in out and served == ["ok"],
                          f"rc={rc} server={served} out={out[-400:]!r} err={err[-300:]!r}")


def check_tls_select_before_handshake(obc, obr, env, bin_dir):
    # ---- 47. a poll of an accepted TLS connection does not make its handshake ----------
    import socket
    import ssl
    import time
    src = os.path.join(SCRIPT_DIR, "tls_select_before_handshake.obs")
    dest = os.path.join(SCRIPT_DIR, "tls_select_before_handshake.obe")
    rc, out, err = run([obc, "-src", src, "-lib", "cipher,collect,xml,json,net", "-dest", dest], env=env, cwd=bin_dir)
    check("tls_select_before_handshake compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return
    with tempfile.TemporaryDirectory() as scratch:
        made = make_loopback_tls_cert(scratch)
        if not made:
            print("  [SKIP] TLS Select before the handshake: no openssl command to make a certificate")
            return
        cert, key = made
        for jit in ("--jit=off", "--jit=1"):
            with tempfile.TemporaryDirectory() as signal_dir:
                server = subprocess.Popen([obr, jit, dest, cert, key, signal_dir], cwd=SCRIPT_DIR, env=env,
                                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                received = None
                try:
                    port_file = os.path.join(signal_dir, "port")
                    deadline = time.time() + 30
                    while not os.path.exists(port_file) and time.time() < deadline and server.poll() is None:
                        time.sleep(0.02)
                    time.sleep(0.05)
                    with open(port_file) as fh:
                        port = int(fh.read().strip())
                    conn = socket.create_connection(("127.0.0.1", port), timeout=10)
                    # a ClientHello, and then this client reads nothing while the server polls
                    context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
                    context.check_hostname = False
                    context.verify_mode = ssl.CERT_NONE
                    incoming, outgoing = ssl.MemoryBIO(), ssl.MemoryBIO()
                    tls = context.wrap_bio(incoming, outgoing, server_hostname="localhost")
                    try:
                        tls.do_handshake()
                    except ssl.SSLWantReadError:
                        pass
                    conn.sendall(outgoing.read())
                    polled = os.path.join(signal_dir, "polled")
                    deadline = time.time() + 30
                    while not os.path.exists(polled) and time.time() < deadline and server.poll() is None:
                        time.sleep(0.02)
                    # what the server sent while it only polled
                    conn.settimeout(0.5)
                    try:
                        received = conn.recv(65536)
                    except (socket.timeout, TimeoutError):
                        received = b""
                    with open(os.path.join(signal_dir, "done"), "w") as fh:
                        fh.write("done\n")
                    out, err = server.communicate(timeout=30)
                    conn.close()
                except Exception as error:
                    server.kill()
                    out, err = server.communicate()
                    received = None
                    err += repr(error).encode()
                check(f"TLS Select {jit}: twenty polls before the handshake return at once",
                      server.returncode == 0 and b"PASS: tls_select_before_handshake polled" in out,
                      f"rc={server.returncode} out={out[-200:]!r} err={err[-300:]!r}")
                check(f"TLS Select {jit}: and send the client nothing: the handshake is the first read's "
                      f"({'no answer' if received is None else len(received)} bytes arrived)",
                      received == b"", f"received={None if received is None else received[:16]!r}")


def check_compiler_fatal(obc, obr, env, bin_dir):
    # ---- 29. a fatal compiler error: the same text, the same status -------------------
    work = tempfile.mkdtemp(prefix="objk-fatal-")
    try:
        src = os.path.join(work, "hello.obs")
        with open(src, "w", encoding="utf-8", newline="\n") as fh:
            fh.write('class Hello {\n  function : Main(args : String[]) ~ Nil {\n    "hello"->PrintLine();\n  }\n}\n')
        dest = os.path.join(work, "hello.obe")

        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check("fatal: the control program compiles", rc == 0 and os.path.exists(dest),
              err.decode(errors="replace")[-300:])
        if rc != 0:
            return

        # a library that is not there
        missing = os.path.join(work, "missing.obe")
        rc, out, err = run([obc, "-src", src, "-lib", "no_such_library_zq", "-dest", missing],
                           env=env, cwd=bin_dir)
        text = err.decode(errors="replace")
        check("fatal: a missing library exits 1", rc == 1, f"rc={rc} stderr={text[-300:]!r}")
        check("fatal: and names the library file",
              "Unable to read library: '" in text and "no_such_library_zq.obl'" in text,
              f"stderr={text[-300:]!r}")
        check("fatal: and is not reported as an internal error", "internal error" not in text,
              f"stderr={text[-300:]!r}")
        check("fatal: and writes no program", not os.path.exists(missing))

        # an executable named as a library: reached after the file is read and unpacked
        lib_dir = os.path.join(work, "lib")
        os.makedirs(lib_dir)
        real_lib = env["OBJECK_LIB_PATH"]
        for name in ("lang.obl", "gen_collect.obl"):
            shutil.copy(os.path.join(real_lib, name), os.path.join(lib_dir, name))
        shutil.copy(dest, os.path.join(lib_dir, "exe_as_lib.obl"))
        lib_env = dict(env)
        lib_env["OBJECK_LIB_PATH"] = lib_dir + os.sep
        rc, out, err = run([obc, "-src", src, "-lib", "exe_as_lib", "-dest", missing],
                           env=lib_env, cwd=bin_dir)
        text = err.decode(errors="replace")
        check("fatal: an executable named as a library exits 1", rc == 1, f"rc={rc} stderr={text[-300:]!r}")
        check("fatal: and says so",
              "Unable to use executable '" in text and "as linked library." in text,
              f"stderr={text[-300:]!r}")
        check("fatal: and writes no program either", not os.path.exists(missing))
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_model_bundle_run(obc, obr, env, bin_dir):
    # A model in a bundle runs itself when a class in no bundle has its name. Several sources, since a file with a
    # bundle holds nothing else, which is why this is not a test of run_regression. It ran the other class: false.
    work = tempfile.mkdtemp(prefix="objk-model-bundle-")
    try:
        texts = (("other", """use System.AI;
class Coin {
	function : public : Run(trace : ProbTrace, p : Float) ~ Bool { return false; }
}
"""), ("shop", """use System.AI;
bundle Shop {
	model Coin(p : Float) ~ Bool { return sample Bernoulli(p); }
	class Teller {
		function : public : Ask() ~ Float { return (infer Shop.Coin(1.0) using enumerate())->Probability(true); }
	}
}
"""), ("main", """use System.AI;
use Shop;
class ModelBundleRun {
	function : Main(args : String[]) ~ Nil {
		here := (infer Shop.Coin(1.0) using enumerate())->Probability(true);
		"bundle {$Teller->Ask()} main {$here}"->PrintLine();
	}
}
"""))
        paths = []
        for name, text in texts:
            paths.append(os.path.join(work, name + ".obs"))
            with open(paths[-1], "w", encoding="utf-8", newline="\n") as fh:
                fh.write(text)
        dest = os.path.join(work, "bundle.obe")
        rc, out, err = run([obc, "-src", ",".join(paths), "-lib", "gen_collect,ai", "-dest", dest], env=env, cwd=bin_dir)
        check("model in a bundle: compiles beside a class of its name", rc == 0, (out + err).decode(errors="replace")[-300:])
        if rc == 0:
            rc, out, err = run([obr, dest], env=env, cwd=bin_dir)
            text = out.decode(errors="replace")
            check("model in a bundle: runs its own body", rc == 0 and "bundle 1 main 1" in re.sub(r"1\.0*\b", "1", text), f"rc={rc} out={text[-300:]!r}")
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_gc_roots_audit(obc, obr, env, bin_dir):
    # ---- 24. the operand-stack reference maps agree with the live stacks -----------
    audit_env = dict(env)
    audit_env["OBJECK_GC_ROOTS"] = "audit"
    for name in ("gc_cond_value_root", "opt_inline_and_or_slots", "closure_nested_capture", "collect_hash_open",
                 "get_class_height_test"):
        src = os.path.join(SCRIPT_DIR, name + ".obs")
        dest = os.path.join(SCRIPT_DIR, name + ".obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check(f"{name} compiles for the roots audit", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc != 0:
            continue
        rc, out, err = run([obr, "--jit=off", "--nursery=256k", dest], env=audit_env, cwd=SCRIPT_DIR, timeout=300)
        check_roots_audit_counts(name, rc, out, err)


def check_roots_audit_counts(name, rc, out, err):
    # the summary an OBJECK_GC_ROOTS=audit run prints at exit: every count that
    # means the maps and the live stacks disagree must be zero
    numbers = re.compile(r"(\w+)=(\d+)")
    text = err.decode(errors="replace")
    counts = {}
    for line in text.splitlines():
        if line.startswith("[gc-roots]") and not line.startswith("[gc-roots]   "):
            for key, value in numbers.findall(line):
                counts[key] = int(value)
    notes = [l for l in text.splitlines() if l.startswith("[gc-roots]   ")][:6]
    check(f"{name} passes under the roots audit", rc == 0, f"rc={rc} out={out[-200:]!r}")
    check(f"the roots audit ran on {name}", counts.get("collections", 0) > 0 and "built" in counts,
          f"counts={counts!r}")
    for key, what in (("failed", "every reference map builds"),
                      ("mismatched_threads", "every thread's frames account for its whole stack"),
                      ("ref_points_at_nothing", "no reference-typed word points at nothing"),
                      ("int_points_at_object", "no Int- or Float-typed word points at an object"),
                      ("jit_value_slot_at_object", "no compiled frame's value slot holds an object")):
        check(f"{name}: {what}", counts.get(key, -1) == 0, f"{key}={counts.get(key)} notes={notes!r}")


def check_int_not_relocated(obc, obr, env, bin_dir):
    # ---- 25. a minor collection leaves an Int alone (#1452) ------------------------
    src = os.path.join(SCRIPT_DIR, "gc_int_not_relocated.obs")
    for opt in ("s0", "s3"):
        dest = os.path.join(SCRIPT_DIR, "gc_int_not_relocated_" + opt + ".obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest, "-opt", opt], env=env, cwd=bin_dir)
        check(f"gc_int_not_relocated compiles at -opt {opt}", rc == 0 and os.path.exists(dest),
              err.decode(errors="replace")[-300:])
        if rc != 0:
            continue
        rc, out, err = run([obr, "--jit=off", "--nursery=64k", dest], env=env, cwd=SCRIPT_DIR, timeout=300)
        # no trigger since instance IDs became counters: a regression guard, not proof
        # that the maps type the stack (see this section's description)
        check(f"no pending Int is rewritten interpreted at -opt {opt} (64k nursery)",
              rc == 0 and b"PASS: no pending Int was rewritten" in out, f"rc={rc} out={out[-200:]!r}")


def check_entry_zeroes_spill_slots(obc, obr, env, bin_dir):
    # ---- 26. a spill slot is a root only while it holds a pending value --------------
    src = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "jit_stale_spill_slot.obs")
    for opt in ("s0", "s3"):
        dest = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "jit_stale_spill_slot_" + opt + ".obe")
        rc, out, err = run([obc, "-src", src, "-opt", opt, "-dest", dest], env=env, cwd=bin_dir)
        check(f"stale spill slot fixture compiles at -opt {opt}", rc == 0 and os.path.exists(dest),
              err.decode(errors="replace")[-300:])
        if rc != 0:
            continue

        for label, flags in (("--jit=1", ["--jit=1"]), ("--jit=off", ["--jit=off"])):
            rc, out, err = run([obr] + flags + [dest], env=env, cwd=bin_dir, timeout=300)
            check(f"no stale spill slot keeps a dead array alive (-opt {opt}, {label})",
                  rc == 0 and b"PASS: the dead array was collected" in out,
                  f"rc={rc} out={out[-300:]!r} stderr={err.decode(errors='replace')[-300:]!r}")


def check_gc_roots_jit_bridge(obc, obr, env, bin_dir):
    # ---- 27. the maps type the stack right across compiled-to-interpreted calls -------
    audit_env = dict(env)
    audit_env["OBJECK_GC_ROOTS"] = "audit"
    # the interpreted callee must stay interpreted for compiled code to call back
    audit_env["OBJECK_JIT_THRESHOLD"] = "999999999"
    src = os.path.join(SCRIPT_DIR, "gc_roots_jit_bridge.obs")
    for opt in ("s0", "s3"):
        name = f"gc_roots_jit_bridge (-opt {opt}, JIT on)"
        dest = os.path.join(SCRIPT_DIR, "gc_roots_jit_bridge_" + opt + ".obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest, "-opt", opt], env=env, cwd=bin_dir)
        check(f"{name} compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc != 0:
            continue
        rc, out, err = run([obr, "--nursery=64k", dest], env=audit_env, cwd=SCRIPT_DIR, timeout=300)
        check_roots_audit_counts(name, rc, out, err)
        check(f"{name} built every tree intact", b"PASS: every tree built across the bridge is intact" in out,
              f"out={out[-200:]!r}")


def check_address_int_pending(obc, obr, env, bin_dir):
    # ---- 28. an Int equal to an object's address survives a collection (#1473) ------
    src = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "gc_address_int_pending.obs")
    hooks_env = dict(env)
    hooks_env["OBJECK_GC_TEST_HOOKS"] = "1"
    conservative_env = dict(hooks_env)
    conservative_env["OBJECK_GC_ROOTS"] = "conservative"
    for opt in ("s0", "s3"):
        dest = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "gc_address_int_pending_" + opt + ".obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest, "-opt", opt], env=env, cwd=bin_dir)
        check(f"gc_address_int_pending compiles at -opt {opt}", rc == 0 and os.path.exists(dest),
              err.decode(errors="replace")[-300:])
        if rc != 0:
            continue

        flags = ["--jit=off", "--nursery=64k"]
        rc, out, err = run([obr] + flags + [dest], env=hooks_env, cwd=SCRIPT_DIR, timeout=300)
        check(f"no pending address-valued Int is rewritten interpreted at -opt {opt}",
              rc == 0 and b"PASS: no pending address-valued Int was rewritten" in out,
              f"rc={rc} out={out[-200:]!r}")

        rc, out, err = run([obr] + flags + [dest], env=conservative_env, cwd=SCRIPT_DIR, timeout=300)
        check(f"the old guess rewrites a pending address-valued Int (negative control, -opt {opt})",
              rc == 1 and b"FAIL: " in out and b"changed by a collection" in out,
              f"rc={rc} out={out[-200:]!r}")

        # A compiled frame spills the pending Int to a value slot the collector never
        # reads (GC roots phases 3 and 4: AMD64 and ARM64), so it survives too; the old
        # window over every slot (OBJECK_GC_ROOTS=conservative) is the negative control
        # for compiled code.
        rc, out, err = run([obr, "--jit=1", "--nursery=64k", dest], env=hooks_env, cwd=SCRIPT_DIR, timeout=300)
        check(f"no pending address-valued Int is rewritten compiled at -opt {opt}",
              rc == 0 and b"PASS: no pending address-valued Int was rewritten" in out,
              f"rc={rc} out={out[-200:]!r}")

        rc, out, err = run([obr, "--jit=1", "--nursery=64k", dest], env=conservative_env, cwd=SCRIPT_DIR, timeout=300)
        check(f"the old guess rewrites a pending address-valued Int in compiled code (negative control, -opt {opt})",
              rc == 1 and b"FAIL: " in out and b"changed by a collection" in out,
              f"rc={rc} out={out[-200:]!r}")

        rc, out, err = run([obr] + flags + [dest], env=env, cwd=SCRIPT_DIR, timeout=300)
        check(f"the hook is inert without OBJECK_GC_TEST_HOOKS (-opt {opt})",
              rc == 2 and b"returned 0" in out, f"rc={rc} out={out[-200:]!r}")


# Section 30: inputs the loader fuzz target (tools/fuzz/loader) found, reduced. Each
# '.img' is a decompressed program image; the check stamps it with this toolchain's
# version and compresses it the way obc does, so the loader reaches the code the
# input was found in. Each must be refused with its message and status 1.
LOADER_INPUTS = [
    # (fixture, the loader's message, what it was before the fix)
    ("class_count_huge.img", "invalid element count", "a 16 GB allocation for the class tables"),
    ("method_count_huge.img", "invalid element count", "a 16 GB allocation for a method table"),
    ("interface_count_huge.img", "invalid interface count", "a 16 GB allocation, std::bad_alloc"),
    ("class_id_repeated.img", "duplicate class id", "an unset class slot read: SIGSEGV"),
    ("method_id_repeated.img", "duplicate method id", "an unset method slot read: SIGSEGV"),
    ("method_signature_bad.img", "Invalid method signature", "unset program fields freed on the way out"),
    ("instruction_unknown.img", "unknown instruction", "exit 1 without a word"),
    # not findings: the two fields a method record gained for 'obr --mcp' (MAGIC_NUM_EXE
    # 0xffc0), each held to what the compiler writes
    ("method_flag_unknown.img", "method flag out of range", "a field the loader reads since 0xffc0"),
    ("method_mcp_entry_not_function.img", "marked as its class's MCP entry", "a field the loader reads since 0xffc0"),
]


def obe_image_of(path):
    """The decompressed image of an .obe obc wrote ([uncompressed size:4][zlib])."""
    import zlib
    with open(path, "rb") as f:
        data = f.read()
    zlib_at_4 = len(data) >= 6 and data[4] == 0x78 and (0x78 * 256 + data[5]) % 31 == 0
    return zlib.decompress(data if data[:1] == b"\x78" and not zlib_at_4 else data[4:])


def obe_file_of(image):
    import struct
    import zlib
    return struct.pack("<I", len(image)) + zlib.compress(image, 9)


def loader_refused(rc, err, message):
    """obr refused the input with its message and a plain failure status: 1, or on
    Windows the -1 Execute returns for a load error raised as an exception (an
    unparsable method signature). Never a signal, a Windows exception code
    (0xC0000005 and kin) or anything from the interpreter."""
    plain = rc == 1 or (os.name == "nt" and rc in (-1, 0xFFFFFFFF))
    return plain and message in err and ">>> virtual machine" not in err


def verifier_cases(image):
    """(name, message, image) for the verification pass (Loader::Verify): the control
    program with one operand changed, each a rule the loader did not check before.
    The first instruction of each kind anywhere in the program is the one changed."""
    import struct
    sys.path.insert(0, os.path.join(SCRIPT_DIR, "..", "..", "tools", "fuzz", "loader"))
    import obe_image
    op = obe_image.OP
    locl = -3498  # instructions::LOCL

    def put(data, at, fmt, value):
        size = struct.calcsize(fmt)
        return data[:at] + struct.pack(fmt, value) + data[at + size:]

    _, classes, _ = obe_image.parse(image)
    codes = [(m, obe_image.method_code(image, m[1], c["debug"])) for c in classes for m in c["methods"]]

    def first(pred):
        for m, (dclrs_at, code) in codes:
            for k, (opcode, at, operands_at) in enumerate(code):
                if pred(opcode, operands_at, code, k):
                    return at, operands_at, code, k
        raise RuntimeError("the control program has no such instruction")

    def operand(at, n=0):
        return struct.unpack_from("<i", image, at + 4 * n)[0]

    cases = []
    _, at = first(lambda o, a, c, k: o == op["JMP"])[:2]
    cases.append(("a jump target outside its method", "jump target outside the method", put(image, at, "<i", 1000000)))
    # a jump operand is the index just past its LBL (StackInstr::JumpTargetIndex); the
    # interpreter, the AMD64 JIT and the ARM64 JIT agree on it only while that holds
    _, at, code, _ = first(lambda o, a, c, k: o == op["JMP"])
    past_no_label = next(i for i in range(1, len(code)) if code[i - 1][0] != op["LBL"])
    cases.append(("a jump that lands just past no label", "jump target is not just past a label",
                  put(image, at, "<i", past_no_label)))
    _, at = first(lambda o, a, c, k: o == op["STOR_INT_VAR"] and operand(a, 1) == locl)[:2]
    cases.append(("a local beyond its frame", "local variable id beyond the frame", put(image, at, "<i", 100000)))
    _, at = first(lambda o, a, c, k: o == op["MTHD_CALL"])[:2]
    cases.append(("a call to a class that does not exist", "class id out of range", put(image, at, "<i", 1000000)))
    cases.append(("a call to a method that does not exist", "method id out of range", put(image, at + 4, "<i", 1000000)))
    _, _, code, k = first(lambda o, a, c, k: o in (op["TRAP"], op["TRAP_RTRN"]) and k > 0 and c[k - 1][0] == op["LOAD_INT_LIT"])
    cases.append(("an unknown trap id", "trap without a known trap id", put(image, code[k - 1][2], "<q", 999999)))
    rtrn_at = next(code[-1][1] for _, (_, code) in codes if code and code[-1][0] == op["RTRN"])
    cases.append(("a method that runs past its end", "can run past its last instruction",
                  put(image, rtrn_at, "<B", op["POP_INT"])))
    dclrs_at = next(d for _, (d, _) in codes if operand(d) > 0)
    cases.append(("an unknown declaration type", "unknown declaration type", put(image, dclrs_at + 4, "<i", 7)))
    cases.append(("a start method that does not exist", "the start method does not exist",
                  put(image, obe_image.start_ids_at(image) + 4, "<i", 1000000)))
    # A method record's parameter count sits after its two strings. -255 was a loader
    # fuzz finding: the JIT turned it into a 2^64-entry table and ran out of memory.
    method_at = next(m[1] for c in classes for m in c["methods"])
    reader = obe_image.Reader(image, method_at)
    reader.int()
    obe_image.skip_method_flags(reader)
    reader.string()
    obe_image.read_return(reader)
    # The operand stack (Loader::Verify walks every method with the reference-map builder).
    # Each is a one-operand change found by the loader fuzzer, made on the first place the
    # control program offers it.
    # A store that pops two words where one was pushed: a parameter store turned into a
    # func-ref store (two words).
    # The method's arguments are on the operand stack when it starts, and its leading
    # parameter stores drain them; with exactly as many stores as parameters, turning
    # the last one into a two-word store pops one word more than is there.
    def leading_stores(m, code):
        n = 0
        while n < len(code) and code[n][0] == op["STOR_INT_VAR"]:
            n += 1
        r = obe_image.Reader(image, m[1])
        r.int()
        obe_image.skip_method_flags(r)
        r.string()
        obe_image.read_return(r)
        return n if n >= 1 and n == r.int() else 0

    store_at = next(code[leading_stores(m, code) - 1][1] for m, (_, code) in codes if leading_stores(m, code))
    # (refused since by the rule that a method begins with one store for each parameter
    # word; section 34 has a pop of an empty stack that only the stack rule catches)
    cases.append(("a parameter store that pops more than was pushed", "does not begin by storing its parameters",
                  put(image, store_at, "<B", op["STOR_FUNC_VAR"])))
    # An array load given a second index nobody pushed.
    _, at = first(lambda o, a, c, k: o == op["LOAD_CHAR_ARY_ELM"])[:2]
    cases.append(("an array load that pops an index too many", "the operand stack runs out", put(image, at, "<i", 2)))
    # A receiver replaced by an integer literal: a call through an address nobody allocated.
    _, at, code, k = first(lambda o, a, c, k: o == op["LOAD_INT_VAR"] and operand(a, 1) == locl and
                           k + 1 < len(c) and c[k + 1][0] == op["MTHD_CALL"])
    cases.append(("an integer literal used as a call's receiver", "an integer literal used as a reference",
                  put(image, code[k][1], "<B", op["LOAD_INT_LIT"])))
    cases.append(("a negative parameter count", "parameter count out of range", put(image, reader.pos, "<i", -255)))
    cases.append(("a parameter count beyond the declarations", "parameter count out of range",
                  put(image, reader.pos, "<i", 100000)))
    return cases


def check_loader_rejects_malformed(obc, obr, env, bin_dir):
    # ---- 30. the loader refuses malformed programs with a message, never a crash ----
    fixture_dir = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "loader")
    with tempfile.TemporaryDirectory() as scratch:
        src = os.path.join(scratch, "loader_control.obs")
        with open(src, "w") as f:
            f.write('class LoaderControl { function : Main(args : String[]) ~ Nil { "loaded"->PrintLine(); } }\n')
        control = os.path.join(scratch, "loader_control.obe")
        rc, out, err = run([obc, "-src", src, "-dest", control], env=env, cwd=bin_dir)
        check("loader control fixture compiles", rc == 0 and os.path.exists(control), err.decode(errors="replace")[-300:])
        if rc != 0:
            return
        image = obe_image_of(control)
        # The header the loader checks before anything else: the toolchain version
        # and the executable magic number, four bytes each. Each fixture gets this
        # toolchain's pair, so neither check can refuse it first (the magic moved
        # with GC roots phase 6, which would have refused every image as "compiled
        # before ..." and hidden the malformation each one is there to exercise).
        header = image[:8]

        # The control: the same image, decompressed and packed again by this check,
        # must load and run. Without it a packing mistake here would make every case
        # below a refusal for the wrong reason.
        repacked = os.path.join(scratch, "loader_repacked.obe")
        with open(repacked, "wb") as f:
            f.write(obe_file_of(image))
        rc, out, err = run([obr, repacked], env=env, cwd=bin_dir)
        check("an image repacked by this check loads and runs (control)",
              rc == 0 and b"loaded" in out, f"rc={rc} out={out[-200:]!r} err={err[-300:]!r}")

        # Files too short to hold the size header: read four bytes deep and inflated
        # with a length that had underflowed to nearly 2^64.
        for name, data in (("an empty", b""), ("a one-byte", b"\x01"), ("a three-byte", b"\x01\x02\x03")):
            path = os.path.join(scratch, "short.obe")
            with open(path, "wb") as f:
                f.write(data)
            rc, out, err = run([obr, path], env=env, cwd=bin_dir)
            text = err.decode(errors="replace")
            check(f"{name} .obe is refused, not read past its end",
                  loader_refused(rc, text, "Unable to uncompress file"), f"rc={rc} err={text[-300:]!r}")

        for name, message, about in LOADER_INPUTS:
            with open(os.path.join(fixture_dir, name), "rb") as f:
                case = header + f.read()[8:]
            path = os.path.join(scratch, name.replace(".img", ".obe"))
            with open(path, "wb") as f:
                f.write(obe_file_of(case))
            rc, out, err = run([obr, path], env=env, cwd=bin_dir, timeout=60)
            text = err.decode(errors="replace")
            check(f"loader refuses {name} ({about})", loader_refused(rc, text, message),
                  f"rc={rc} err={text[-300:]!r}")

        # The verification pass: the control program, which loads and runs above,
        # with one operand changed. Before the pass each of these was loaded and run.
        for about, message, case in verifier_cases(image):
            path = os.path.join(scratch, "verify_case.obe")
            with open(path, "wb") as f:
                f.write(obe_file_of(case))
            rc, out, err = run([obr, path], env=env, cwd=bin_dir, timeout=60)
            text = err.decode(errors="replace")
            check(f"the loader's verification refuses {about}", loader_refused(rc, text, message),
                  f"rc={rc} err={text[-300:]!r}")


def with_instructions(image, code, at, added):
    """The image with instructions put before the one at 'at' of the method whose code is
    'code' (obe_image.method_code): (name, operand integers) each. What jumps past them does."""
    import struct
    import obe_image
    jumps = {obe_image.OP["JMP"], obe_image.OP["TRY_START"]}
    out = bytearray(image)
    for which, _, operands in code:
        target = struct.unpack_from("<i", image, operands)[0] if which in jumps else 0
        if target > at:
            struct.pack_into("<i", out, operands, target + len(added))
    struct.pack_into("<I", out, code[0][1] - 4, len(code) + len(added))
    raw = b"".join(bytes([obe_image.OP[name]]) + (struct.pack("<q", *ints) if name == "LOAD_INT_LIT" else struct.pack(f"<{len(ints)}i", *ints))
                   for name, *ints in added)
    return bytes(out[:code[at][1]] + raw + out[code[at][1]:])


def changed_program_cases(image):
    """(about, message, image) for section 34: the control program with one thing changed.
    Instructions are found by what they are, in the control's own methods."""
    import struct
    sys.path.insert(0, os.path.join(SCRIPT_DIR, "..", "..", "tools", "fuzz", "loader"))
    import obe_image
    op = obe_image.OP
    locl, inst, cls_ctx = -3498, -3499, -3500  # instructions::LOCL, INST, CLS
    literal_ids = dict(zip(("char", "chars", "int", "byte", "bool", "float"), range(-3994, -3988)))

    _, classes, _ = obe_image.parse(image)
    class_ids = {c["name"]: struct.unpack_from("<i", image, c["start"])[0] for c in classes}

    def record(name):
        """(class, method start) of the one method whose name begins with 'name'."""
        found = [(c, m[1]) for c in classes for m in c["methods"] if m[0].startswith(name)]
        if len(found) != 1:
            raise RuntimeError(f"the control program has {len(found)} methods named {name}")
        return found[0]

    def code_of(name):
        c, start = record(name)
        return obe_image.method_code(image, start, c["debug"])[1]

    def header(name):
        """Offsets of the method's id, parameter count and frame size."""
        c, start = record(name)
        r = obe_image.Reader(image, start)
        r.int()
        obe_image.skip_method_flags(r)
        r.string()
        obe_image.read_return(r)
        return start, r.pos, r.pos + 4

    def operand(at, n=0):
        return struct.unpack_from("<i", image, at + 4 * n)[0]

    def literal(at):
        return struct.unpack_from("<q", image, at)[0]

    def put(at, fmt, value, data=None):
        data = image if data is None else data
        return data[:at] + struct.pack(fmt, value) + data[at + struct.calcsize(fmt):]

    def find(name, pred):
        code = code_of(name)
        for k in range(len(code)):
            if pred(code, k):
                return code, k
        raise RuntimeError(f"the control program has no such instruction in {name}")

    def is_op(code, k, name, *operands):
        if k < 0 or k >= len(code) or code[k][0] != op[name]:
            return False
        return all(want is None or operand(code[k][2], n) == want for n, want in enumerate(operands))

    cases = []

    # --- the start method, which no call holds to its declarations ---
    c, start = record("LoaderVerifyControl:Main")
    args = obe_image.read_dclrs(obe_image.Reader(image, obe_image.method_code(image, start, c["debug"])[0]), c["debug"])[0]
    cases.append(("a start method that takes a Char[]", "the start method does not take a String[]",
                  image[:args.at] + struct.pack("<i", -1496) + image[args.end:]))
    cases.append(("a start method that takes another class's array", "the start method does not take a String[]",
                  put(args.of_at, "<i", class_ids["Shape"])))

    # --- what the walk does not model: it stopped there, and left the rest unchecked ---
    code, k = find("LoaderVerifyControl:Guarded", lambda c, k: is_op(c, k, "TRY_START"))
    cases.append(("a jump table's slot that no table has", "an instruction the map does not model",
                  with_instructions(image, code, k, [("JMP_TABLE_SLOT", operand(code[k][2]) + 1)])))

    # --- the regions of a 'try': the interpreter keeps the handlers beside the call stack ---
    code, k = find("LoaderVerifyControl:Guarded", lambda c, k: is_op(c, k, "TRY_START"))
    leaves = len(code) - 1
    if not is_op(code, leaves, "RTRN"):
        raise RuntimeError("Guarded does not end with its return")
    again = ("TRY_START", *struct.unpack_from("<2i", image, code[k][2]))
    cases.append(("a return inside a try region", "a return inside a try region",
                  with_instructions(image, code, leaves - 1, [again])))
    cases.append(("the end of a try region that is not open", "the end of a try region that is not open",
                  with_instructions(image, code, leaves, [("TRY_END",)])))
    cases.append(("a try region opened twice and closed once", "control flow joins inside different try regions",
                  with_instructions(image, code, k, [(again[0], again[1] + 1, again[2])])))
    pushed = with_instructions(image, code, k, [("LOAD_INT_LIT", 7)])
    _, pushed_classes, _ = obe_image.parse(pushed)
    at, debug = [(m[1], c["debug"]) for c in pushed_classes for m in c["methods"] if m[0].startswith("LoaderVerifyControl:Guarded")][0]
    cases.append(("a try region that takes what was on the stack", "a try region that takes what was on the stack before it",
                  with_instructions(pushed, obe_image.method_code(pushed, at, debug)[1], k + 2, [("POP_INT",)])))

    # --- a method without a body, a word of the frame that is no variable's ---
    code = code_of("Tally:Bump")
    count_at = code[0][1] - 4
    count = struct.unpack_from("<I", image, count_at)[0]
    # (the records of the instructions follow one another, and the next record them)
    last_op, _, last_at = code[-1]
    end = last_at + (8 if last_op in (op["LOAD_INT_LIT"], op["LOAD_FLOAT_LIT"]) else 4 * obe_image.OPERAND_INTS.get(last_op, 0))
    if count == len(code):
        cases.append(("a call to a method without a body", "a call to a method that has no body",
                      image[:count_at] + struct.pack("<I", 0) + image[end:]))
    code, k = find("Tally:Bump", lambda c, k: is_op(c, k, "LOAD_INT_VAR", None, locl))
    cases.append(("a load of a word the method does not declare", "a word of the frame the method does not declare",
                  put(code[k][2], "<i", 12)))
    code, k = find("Tally:Bump", lambda c, k: is_op(c, k, "STOR_INT_VAR", None, locl))
    cases.append(("a store to a word the method does not declare", "a word of the frame the method does not declare",
                  put(code[k][2], "<i", 12)))

    # --- what a value is made as, against what it is used as ---
    code, k = find("LoaderVerifyControl:Mean", lambda c, k: is_op(c, k, "ADD_INT") and is_op(c, k + 1, "I2F"))
    cases.append(("a sum read through as an array", "a number used as a reference",
                  put(code[k + 1][1], "<B", op["LOAD_ARY_SIZE"])))
    cases.append(("a sum used as a float", "an integer or a reference used as a float",
                  put(code[k + 1][1], "<B", op["F2I"])))
    code, k = find("LoaderVerifyControl:Half", lambda c, k: is_op(c, k, "DIV_FLOAT"))
    cases.append(("floats used as integers", "a float used as an integer or a reference",
                  put(code[k][1], "<B", op["ADD_INT"])))
    # the array a loop reads an element of, replaced by the local the loop adds into
    code, k = find("LoaderVerifyControl:Sum", lambda c, k: is_op(c, k, "LOAD_INT_VAR", None, locl) and is_op(c, k + 1, "LOAD_INT_ARY_ELM"))
    _, j = find("LoaderVerifyControl:Sum", lambda c, k: is_op(c, k, "ADD_INT") and is_op(c, k + 1, "STOR_INT_VAR", None, locl))
    counter = operand(code[j + 1][2])
    cases.append(("a local that holds a sum read through as an array", "a number stored to a local that is used as a reference",
                  put(code[k][2], "<i", counter)))

    # --- objects and arrays ---
    # Main: the Int[] literal's local and the new Square's local
    main = code_of("LoaderVerifyControl:Main")
    k = next(k for k in range(len(main)) if is_op(main, k, "TRAP_RTRN") and literal(main[k - 1][2]) == literal_ids["int"])
    ints_local = operand(main[k + 1][2])
    k = next(k for k in range(len(main)) if is_op(main, k, "NEW_OBJ_INST", class_ids["Square"]))
    new_square = k
    square_local = next(operand(main[j][2]) for j in range(k, len(main))
                        if main[j][0] in (op["STOR_INT_VAR"], op["COPY_INT_VAR"]) and operand(main[j][2], 1) == locl)
    k = next(k for k in range(len(main)) if is_op(main, k, "LOAD_INT_VAR", ints_local, locl))
    cases.append(("an object passed as an Int[]", "an object used as an array", put(main[k][2], "<i", square_local)))
    cases.append(("a constructor called on a new object of another class", "a method called on a new object of another class",
                  put(main[new_square][2], "<i", class_ids["LoaderVerifyControl"])))

    # --- instance and class memory ---
    code, k = find("Shape:Count", lambda c, k: is_op(c, k, "LOAD_CLS_MEM"))
    cases.append(("a class variable read from the instance", "a class variable read from something other than class memory",
                  put(code[k][1], "<B", op["LOAD_INST_MEM"])))
    code, k = find("Shape:GetId", lambda c, k: is_op(c, k, "LOAD_INST_MEM") and is_op(c, k + 1, "LOAD_INT_VAR", None, inst))
    cases.append(("an instance variable read from class memory", "class memory used as an object or an array",
                  put(code[k][1], "<B", op["LOAD_CLS_MEM"])))
    # Square has one field more than Shape: its index is past a Shape
    side = operand(find("Square:Area", lambda c, k: is_op(c, k, "LOAD_FLOAT_VAR", None, inst))[0][1][2])
    cases.append(("a subclass's field read in the parent class", "an instance variable beyond the object's class",
                  put(code[k + 1][2], "<i", side)))

    # --- the operand stack ---
    code, k = find("Shape:GetId", lambda c, k: is_op(c, k, "LOAD_INST_MEM"))
    cases.append(("a pop of a word nobody pushed", "the operand stack runs out", put(code[k][1], "<B", op["POP_INT"])))
    code, k = find("Square:New", lambda c, k: is_op(c, k, "POP_INT"))
    cases.append(("a method that returns with a word too many", "words on the operand stack where the method returns 1",
                  put(code[k][1], "<B", op["LOAD_INST_MEM"])))

    # --- literals copied from the constant tables ---
    k = next(k for k in range(len(main)) if is_op(main, k, "TRAP_RTRN") and literal(main[k - 1][2]) == literal_ids["int"])
    cases.append(("an Int[] literal from outside the table", "literal copy from an index outside the constant table",
                  put(main[k - 2][2], "<q", 1000000)))
    cases.append(("an Int[] literal larger than its constant", "literal copy larger than its literal",
                  put(main[k - 4][2], "<q", 400)))
    cases.append(("an Int[] literal copied into a Byte[]", "literal copy without its array allocation",
                  put(main[k - 3][1], "<B", op["NEW_BYTE_ARY"])))
    k = next(k for k in range(len(main)) if is_op(main, k, "TRAP_RTRN") and literal(main[k - 1][2]) == literal_ids["char"])
    cases.append(("a string literal longer than its constant", "literal copy larger than its literal",
                  put(main[k - 4][2], "<q", 100000)))
    cases.append(("a string literal from a negative index", "literal copy from an index outside the constant table",
                  put(main[k - 2][2], "<q", -1)))

    # --- method records ---
    code = code_of("Shape:Fill")
    cases.append(("a method that loads where it stores its parameter", "does not begin by storing its parameters",
                  put(code[0][1], "<B", op["LOAD_INT_VAR"])))
    _, params_at, _ = header("Shape:Fill")
    cases.append(("a parameter count that is not the signature's", "parameter count does not match the method's signature",
                  put(params_at, "<i", 0)))
    start, _, _ = header("LoaderVerifyControl:Twice")
    cases.append(("a start method that takes three words", "the start method does not take one parameter",
                  put(obe_image.start_ids_at(image) + 4, "<i", struct.unpack_from("<i", image, start)[0])))
    code, k = find("LoaderVerifyControl:Twice", lambda c, k: is_op(c, k, "DYN_MTHD_CALL"))
    cases.append(("a function call with an unknown return type", "function call with an unknown return type",
                  put(code[k][2] + 4, "<i", 7)))
    # (an array comes back as any other reference does: the JIT took no result for these)
    for name, kind in (("Byte[]", 1001), ("Char[]", 1002), ("Int[]", 1006)):
        cases.append((f"a function call said to leave a {name}", "function call with an unknown return type",
                      put(code[k][2] + 4, "<i", kind)))

    # --- traps: the instruction and count its id takes (core/shared/trap_signatures.h) ---
    k = next(k for k in range(len(main)) if is_op(main, k, "TRAP_RTRN") and literal(main[k - 1][2]) == literal_ids["char"])
    cases.append(("a trap id changed to one that takes other words", "takes 2 words, not 3",
                  put(main[k - 1][2], "<q", literal_ids["char"] - 1)))
    cases.append(("a literal copy written TRAP", "is written TRAP_RTRN", put(main[k][1], "<B", op["TRAP"])))

    # --- a frame holds its declarations ---
    _, _, frame_at = header("Shape:Fill")
    cases.append(("a frame smaller than its declarations", "frame size below the method's declarations",
                  put(frame_at, "<i", 0)))

    # --- function values ---
    def function_literal(c, k):
        return is_op(c, k, "LOAD_INT_LIT") and literal(c[k][2]) > (1 << 32)
    code, k = find("LoaderVerifyControl:AddThree", function_literal)
    three = code[k][2]
    join, j = find("LoaderVerifyControl:Join", function_literal)
    cases.append(("a function value that names a lambda of another type",
                  "a function value used with other parameters or another return than its method's",
                  put(code[k][2], "<q", literal(join[j][2]))))
    cases.append(("a function value that names no method", "a function value that names no method",
                  put(code[k][2], "<q", literal(code[k][2]) | 0xFFFF)))
    # the lambda's body cut down to its return: what a compiler intrinsic's placeholder looks like
    made_in = next(c for c in classes if c["name"] == "LoaderVerifyControl")
    start = next(m[1] for m in made_in["methods"] if re.search(r":#\{L\d+\}#:$", m[0]))
    body = obe_image.method_code(image, start, made_in["debug"])[1]
    if body[-1][0] != op["RTRN"]:
        raise RuntimeError("the lambda that takes nothing does not end with its return")
    bare = image[:body[0][1] - 4] + struct.pack("<I", 1) + image[body[-1][1]:]
    cases.append(("a function value whose method is a bare return",
                  "a function value whose method returns no value where its type names one", bare))
    code, k = find("LoaderVerifyControl:AddN", lambda c, k: is_op(c, k, "NEW_FUNC_INST"))
    cases.append(("a closure of the size of another lambda's captures",
                  "a lambda paired with a closure that was not made for its captures",
                  put(code[k][2], "<i", 16)))
    # the size bounds what a field of any object may be, so it is one that some lambda declares
    for size in (0, -8, 24, 0x7ffffff8):
        cases.append((f"a closure of {size} bytes", "function value memory of a size that no lambda captures",
                      put(code[k][2], "<i", size)))
    k = next(n for n in range(k, len(code)) if function_literal(code, n))
    cases.append(("a closure given to a lambda that captures nothing", "a closure given to a method that captures nothing",
                  put(code[k][2], "<q", literal(three))))
    # AddBoth's captures are an Int and a String: the collector marks the second as an object
    klass = next(c for c in classes if c["name"] == "LoaderVerifyControl")
    string_dclr = struct.pack("<ii", -1493, class_ids["System.String"])
    both = struct.pack("<ii", 2, -1499) + string_dclr
    at = image.index(both, klass["start"], klass["methods_at"]) + 4
    for name, captured in (("a number given for a captured reference", string_dclr + string_dclr),
                           ("an object captured as an array", struct.pack("<ii", -1499, -1497))):
        cases.append((name, "a captured variable given another kind of value than the lambda declares",
                      image[:at] + captured + image[at + 12:]))

    # a lambda in place of another with as many parameters and results, of other kinds
    code, k = find("LoaderVerifyControl:Length", function_literal)
    of_string = literal(code[k][2])
    cases.append(("a function value whose method takes a String where its type has an Int",
                  "a function value whose method takes another kind of argument than its type's", put(three, "<q", of_string)))
    code, k = find("LoaderVerifyControl:Text", function_literal)
    cases.append(("a function value whose method returns an Int where its type has a String",
                  "a function value whose method returns another kind of value than its type's",
                  put(code[k][2], "<q", literal(three))))
    code, k = find("LoaderVerifyControl:CallsOwn", function_literal)
    cases.append(("a number passed to a function value whose method takes a String",
                  "an argument of another kind than the function value's method takes", put(code[k][2], "<q", of_string)))

    # --- a Float local is read as a Float ---
    code, k = find("LoaderVerifyControl:Half", lambda c, k: is_op(c, k, "LOAD_FLOAT_VAR", None, locl))
    cases.append(("a Float local read as an integer", "an integer or a reference read from or stored to a Float local",
                  put(code[k][1], "<B", op["LOAD_INT_VAR"])))

    # --- a reference's class, where the image spells one (CLASS_RULES in arch/ref_map.h) ---
    # a String's and an IntRef's parameter stores exchanged
    code = code_of("LoaderVerifyControl:Pair")
    first, second = operand(code[0][2]), operand(code[1][2])
    cases.append(("two object parameters stored to each other's local", "an object stored to a parameter of another class",
                  put(code[1][2], "<i", first, put(code[0][2], "<i", second))))
    # Shape:TwiceFilled calls Fill on its own instance; Tally:Bump has Fill's shape, reads
    # a Tally's field, and Tally is no relative of Shape
    code, k = find("Shape:TwiceFilled", lambda c, k: is_op(c, k, "MTHD_CALL", class_ids["Shape"]))
    bump_class, bump_start = record("Tally:Bump")
    cases.append(("a method of an unrelated class called on the caller's own instance", "a method called on an object of another class",
                  put(code[k][2] + 4, "<i", struct.unpack_from("<i", image, bump_start)[0],
                      put(code[k][2], "<i", class_ids["Tally"]))))
    code, k = find("Square:Area", lambda c, k: is_op(c, k, "LOAD_FLOAT_VAR", None, inst))
    cases.append(("an Int field read as a Float", "an instance variable read as another kind than its class declares",
                  put(code[k][2], "<i", 0)))

    # --- a new array is an array: String's constructor from a String, given the Char[] ---
    k = next(k for k in range(len(main)) if is_op(main, k, "TRAP_RTRN") and literal(main[k - 1][2]) == literal_ids["char"])
    string_new = next(j for j in range(k, len(main)) if is_op(main, j, "MTHD_CALL", class_ids["System.String"]))
    from_string = next(struct.unpack_from("<i", image, m[1])[0] for c in classes if c["name"] == "System.String"
                       for m in c["methods"] if m[0] == "System.String:New:o.System.String,")
    cases.append(("a new Char[] passed as a String", "an array used as an object",
                  put(main[string_new][2] + 4, "<i", from_string)))

    # --- class records ---
    shape = next(c for c in classes if c["name"] == "Shape")
    r = obe_image.Reader(image, shape["start"])
    r.int()
    r.string()
    r.int()
    r.string()
    r.skip(4 * max(r.int(), 0))
    r.byte()
    if r.byte() != 0:
        r.string()
    cases.append(("an instance smaller than its declarations", "instance size below the class's instance declarations",
                  put(r.pos + 4, "<i", 8)))
    for name, at in (("class", r.pos), ("instance", r.pos + 4)):
        larger = struct.unpack_from("<i", image, at)[0] + 8
        cases.append((f"{name} memory larger than its declarations", "class or instance size above what the class declares",
                      put(at, "<i", larger)))

    # Shape's @id, @name, @scale and @values: the constructor stores its Int in the first
    fields = struct.pack("<6i", 4, -1499, -1493, class_ids["System.String"], -1498, -1495)
    at = image.index(fields, shape["start"], shape["methods_at"]) + 4
    cases.append(("an Int stored in a field declared an object", "a field given another kind of value than the class declares",
                  image[:at] + struct.pack("<ii", -1493, -1) + image[at + 4:]))
    cases.append(("an Int[] field declared an object array", "a field given another kind of value than the class declares",
                  image[:at] + struct.pack("<ii", -1492, -1) + image[at + 4:]))

    # --- the class beside a declaration: Ledger's Shape and Tally, which no name tells apart ---
    def dclr_of(name, which):
        """Where the class id of a method's declaration 'which' is."""
        c, start = record(name)
        r = obe_image.Reader(image, obe_image.method_code(image, start, c["debug"])[0])
        return obe_image.read_dclrs(r, c["debug"])[which].of_at

    shape_id, tally_id = class_ids["Shape"], class_ids["Tally"]
    for about, name, context, message in (
            ("a field of an unrelated class used as a receiver", "Ledger:Fields", inst, "a method called on an object of another class"),
            ("a parameter of an unrelated class used as a receiver", "Ledger:Parameters", locl, "a method called on an object of another class"),
            ("an object stored to an array of an unrelated class", "Ledger:Elements", locl, "an object stored to an array of another class")):
        code = code_of(name)
        loads = [k for k in range(len(code)) if is_op(code, k, "LOAD_INT_VAR", None, context)]
        slots = {n: operand(code[k][2]) for k in loads for n in ("Shape:Fill", "Tally:Bump")
                 if is_op(code, k + 1, "MTHD_CALL", class_ids[n.split(":")[0]])}
        if name == "Ledger:Elements":
            # the stored value's load: 'shape' is the parameter before 'tally'
            slots["Shape:Fill"] = slots["Tally:Bump"] - 1
        k = next(k for k in loads if operand(code[k][2]) == slots["Shape:Fill"])
        cases.append((about, message, put(code[k][2], "<i", slots["Tally:Bump"])))
        if name == "Ledger:Elements":
            # the first word of the frame after what is declared (each of one word here)
            c, start = record(name)
            count = struct.unpack_from("<i", image, obe_image.method_code(image, start, c["debug"])[0])[0]
            cases.append(("a word of the frame no declaration covers kept as an object", "a word of the frame the method does not declare", put(code[k][2], "<i", count)))

    ledger = next(c for c in classes if c["name"] == "Ledger")
    later = next(m[1] for m in ledger["methods"] if "#{" in m[0] and
                 any(is_op(obe_image.method_code(image, m[1], False)[1], k, "MTHD_CALL", tally_id)
                     for k in range(len(obe_image.method_code(image, m[1], False)[1]))))
    code = obe_image.method_code(image, later, False)[1]
    k = next(k for k in range(len(code)) if is_op(code, k, "LOAD_INT_VAR", None, inst))
    cases.append(("a captured object of an unrelated class used as a receiver", "a method called on an object of another class",
                  put(code[k][2], "<i", 1 - operand(code[k][2]))))
    cases.append(("a variable past the end of a lambda's captures", "a captured variable beyond the lambda's closure",
                  put(code[k][2], "<i", 2)))
    code, k = find("Ledger:GetTally", lambda c, k: is_op(c, k, "LOAD_INT_VAR", None, inst))
    cases.append(("an object returned where the method declares an unrelated class", "a value returned of another type than the method declares",
                  put(code[k][2], "<i", 0)))
    code, k = find("Ledger:New", function_literal)
    cases.append(("a function value stored to a field of another function type",
                  "a function value stored to a variable of another function type", put(code[k][2], "<q", of_string)))
    # Shape:New keeps its String parameter in @name, the second field; @id, the first, is an Int
    code, k = find("Shape:New", lambda c, k: is_op(c, k, "STOR_INT_VAR", None, inst) and operand(c[k][2]) == 1)
    cases.append(("an object stored to an Int field", "a value stored to a variable declared of another type",
                  put(code[k][2], "<i", 0)))
    fields = struct.pack("<5i", 3, -1493, shape_id, -1493, tally_id)
    at = image.index(fields, ledger["start"], ledger["methods_at"])
    cases.append(("a field declared of an unrelated class", "a value stored to a variable declared of another type",
                  put(at + 16, "<i", shape_id)))
    for value in (len(classes), -3, 0x7fffffff):
        cases.append((f"a field declared of class {value}", "a declaration of an unknown class", put(at + 16, "<i", value)))
    cases.append(("a parameter declared of a class its method's name does not say", "a method declared with other classes than its name says",
                  put(dclr_of("LoaderVerifyControl:Pair", 0), "<i", class_ids["System.IntRef"])))
    cases.append(("an override that takes an unrelated class", "takes or returns another type than the method it overrides",
                  put(dclr_of("Square:Meet", 0), "<i", tally_id)))
    square = next(c for c in classes if c["name"] == "Square")
    cases.append(("a class renamed", "is named for another class", put(image.index(b"Square", square["start"]), "<B", ord("s"))))
    inherited = struct.pack("<6i", 5, -1499, -1493, class_ids["System.String"], -1498, -1495)
    at = image.index(inherited, square["start"], square["methods_at"]) + 20
    cases.append(("a class whose variables do not begin with its parent's", "do not begin with those of its parent 'Shape'",
                  put(at, "<i", -1498)))
    code, k = find("LoaderVerifyControl:Low", lambda c, k: is_op(c, k, "LOAD_BYTE_ARY_ELM"))
    cases.append(("a Byte[] read as an Int[]", "an array used as one of another kind",
                  put(code[k][1], "<B", op["LOAD_INT_ARY_ELM"])))

    # --- the header ---
    cases.append(("a String class id that names another class", "the String class id does not name System.String",
                  put(8, "<i", class_ids["Shape"])))
    return cases


def check_loader_depth_limit(obc, obr, env, bin_dir):
    # ---- the operand-stack limit is met where it is passed, not after the walk ----
    # A method may hold 1,000 words above its arguments (RefMap, MAX_OPERAND_GROWTH).
    # The verifier keeps the stack's state for every instruction and compared the
    # deepest with the limit only when the walk was over, so a method that pushes N
    # words cost N * N / 2 states first: 42 GB to refuse 50,000 pushes. obc cannot
    # write such a method (it builds a long String literal an element at a time, and
    # an expression that needs more than the limit is its own error: stack_depth.h), so
    # the image is made here: N 'LOAD_INT_LIT 0' and N 'POP_INT' put in front of a
    # function that returns 7. With 1,000 it holds 1,000 words and must load and run;
    # with 1,001 it must be refused; with 400,000 it must be refused at the same
    # word, 1,001, which is what says the walk stopped there (it used to name the
    # deepest, after gigabytes).
    import struct
    import time
    sys.path.insert(0, os.path.join(SCRIPT_DIR, "..", "..", "tools", "fuzz", "loader"))
    import obe_image
    message = "the operand stack grows to 1001 words past the arguments"
    with tempfile.TemporaryDirectory() as scratch:
        src = os.path.join(scratch, "depth_limit.obs")
        with open(src, "w", encoding="utf-8") as f:
            f.write(os.linesep.join(["class DepthLimit {", "  function : Seven() ~ Int {", "    return 7;", "  }", "",
                                     "  function : Main(args : String[]) ~ Nil {", "    Seven()->PrintLine();", "  }", "}", ""]))
        control = os.path.join(scratch, "depth_limit.obe")
        rc, out, err = run([obc, "-src", src, "-opt", "s0", "-dest", control], env=env, cwd=bin_dir)
        check("the depth-limit program compiles", rc == 0 and os.path.exists(control), err.decode(errors="replace")[-300:])
        if rc != 0:
            return
        image = obe_image_of(control)
        _, classes, _ = obe_image.parse(image)
        found = [(m, c) for c in classes for m in c["methods"] if ":Seven:" in m[0] and not c["debug"]]
        check("the image holds the function to deepen", len(found) == 1, repr([m[0] for m, _ in found]))
        if len(found) != 1:
            return
        _, code = obe_image.method_code(image, found[0][0][1], False)
        first = code[0][1]
        count_at = first - 4
        count = struct.unpack_from("<I", image, count_at)[0]
        check("the function's instruction count is where the image format puts it", count == len(code), f"{count} != {len(code)}")

        def deepened(n):
            pushes = (bytes([obe_image.OP["LOAD_INT_LIT"]]) + struct.pack("<q", 0)) * n
            pops = bytes([obe_image.OP["POP_INT"]]) * n
            return image[:count_at] + struct.pack("<I", count + 2 * n) + pushes + pops + image[first:]

        verify_env = dict(env)
        verify_env["OBJECK_VERIFY_ONLY"] = "1"
        path = os.path.join(scratch, "deep.obe")
        with open(path, "wb") as f:
            f.write(obe_file_of(deepened(1000)))
        rc, out, err = run([obr, path], env=verify_env, cwd=bin_dir, timeout=120)
        check("1,000 words above the arguments load", rc == 0 and not err.strip(), f"rc={rc} err={err[-300:]!r}")
        rc, out, err = run([obr, "--jit=off", path], env=env, cwd=bin_dir, timeout=120)
        check("and run", rc == 0 and out.strip() == b"7", f"rc={rc} out={out[-100:]!r} err={err[-300:]!r}")
        for n, label in ((1001, "1,001 words"), (400000, "400,000 words: at the 1,001st, not after the walk")):
            with open(path, "wb") as f:
                f.write(obe_file_of(deepened(n)))
            started = time.time()
            rc, out, err = run([obr, path], env=verify_env, cwd=bin_dir, timeout=300)
            text = err.decode(errors="replace")
            check(f"the loader refuses {label} ({time.time() - started:.1f} s)", loader_refused(rc, text, message),
                  f"rc={rc} err={text[-300:]!r}")


def check_loader_generic_arguments(obc, obr, env, bin_dir):
    # ---- 34b. what a generic gives is of the class the generic was given, in every JIT mode ----
    import struct
    sys.path.insert(0, os.path.join(SCRIPT_DIR, "..", "..", "tools", "fuzz", "loader"))
    import obe_image
    src = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "loader_generic_arguments.obs")
    message = "a method called on an object of another class"
    modes = (("the default JIT", []), ("--jit=off", ["--jit=off"]), ("--jit=1", ["--jit=1"]))
    ways = ("Local", "Parameter", "Field", "Nested", "Mapped", "OwnClass", "Element", "Captured")
    with tempfile.TemporaryDirectory() as scratch:
        for opt in ("s0", "s3"):
            control = os.path.join(scratch, f"loader_generic_arguments_{opt}.obe")
            rc, out, err = run([obc, "-src", src, "-lib", "collect", "-opt", opt, "-dest", control], env=env, cwd=bin_dir)
            check(f"loader_generic_arguments compiles at -opt {opt}", rc == 0 and os.path.exists(control),
                  err.decode(errors="replace")[-300:])
            if rc != 0:
                continue
            for label, flags in modes:
                rc, out, err = run([obr] + flags + [control], env=env, cwd=bin_dir)
                check(f"the unchanged program runs with {label} (-opt {opt})", rc == 0 and b"generic arguments 8" in out,
                      f"rc={rc} out={out[-200:]!r} err={err[-300:]!r}")
            image = obe_image_of(control)
            _, classes, _ = obe_image.parse(image)
            see = {}
            for c in classes:
                for name, start, _ in c["methods"]:
                    if name.startswith(("Num:See:", "Wide:See:")):
                        see[c["name"]] = struct.unpack_from("<i", image, c["start"]) + struct.unpack_from("<i", image, start)
            changed = {}
            for c in (c for c in classes if c["name"] == "GenericArguments"):
                for name, start, _ in c["methods"]:
                    for which, _, at in obe_image.method_code(image, start, c["debug"])[1]:
                        if which == obe_image.OP["MTHD_CALL"] and struct.unpack_from("<2i", image, at) == see.get("Num"):
                            changed.setdefault(name, bytearray(image))[at:at + 8] = struct.pack("<2i", *see["Wide"])
            # what nothing says the class of: a value of the class's own type parameter, and
            # what a generic gives read through twice
            def code_in(name):
                c, start = [(c, m[1]) for c in classes for m in c["methods"] if m[0].startswith(name)][0]
                return obe_image.method_code(image, start, c["debug"])[1]
            code = code_in("Holder:Item:")
            changed["Holder:Item (a variable of a T)"] = with_instructions(image, code, len(code) - 1, [("LOAD_INT_VAR", 0, -3499)])
            code = code_in("GenericArguments:Field:")
            at = [k for k, (which, _, _) in enumerate(code) if which == obe_image.OP["MTHD_CALL"]][0] + 1
            changed["GenericArguments:Field (a variable of a variable)"] = with_instructions(
                image, code, at, [("LOAD_INT_VAR", 0, -3499), ("LOAD_INT_VAR", 0, -3499)])
            # (the lambda's name is its creator's: 'GenericArguments:#Captured...')
            lost = [way for way in ways if not any(way in name for name in changed)]
            check(f"every way of getting an object from a generic has its call (-opt {opt})", not lost or lost == ["Captured"] and
                  len(changed) >= len(ways), repr((lost, sorted(changed))))
            for name, case in sorted(changed.items()):
                path = os.path.join(scratch, "changed.obe")
                with open(path, "wb") as f:
                    f.write(obe_file_of(bytes(case)))
                for label, flags in modes:
                    rc, out, err = run([obr] + flags + [path], env=env, cwd=bin_dir, timeout=60)
                    text = err.decode(errors="replace")
                    check(f"the loader refuses another class's method in {name} (-opt {opt}, {label})",
                          loader_refused(rc, text, message if "(" not in name else "a variable the object's class does not declare") and b"generic arguments" not in out, f"rc={rc} out={out[-60:]!r} err={text[-300:]!r}")


def handle_word_image(image):
    """The native_handle_words program with Peek and Poke of each class reading and
    writing the class's handle word."""
    import obe_image
    locl, inst = -3498, -3499
    _, classes, _ = obe_image.parse(image)
    names = [m[0] for c in classes if c["name"] == "Words" for m in c["methods"]]
    for name in names:
        does = name.split(":")[1]
        if not does.startswith(("Peek", "Poke")):
            continue
        c, start = [(c, m[1]) for c in obe_image.parse(image)[1] for m in c["methods"] if m[0] == name][0]
        code = obe_image.method_code(image, start, c["debug"])[1]
        # @handle, @sock or @ctx, the first field; @m0 and @ptr, after a name; @addr, after @sock
        slot = 1 if does[4:] in ("Mutex", "Library", "Udp") else 0
        end = [k for k, (which, _, _) in enumerate(code) if which == obe_image.OP["RTRN"]][0]
        added = [("LOAD_INT_VAR", 0, locl), ("LOAD_INT_VAR", slot, inst), ("ADD_INT",)] if does.startswith("Peek") else \
                [("LOAD_INT_VAR", 1, locl), ("LOAD_INT_VAR", 0, locl), ("STOR_INT_VAR", slot, inst)]
        image = with_instructions(image, code, end, added)
    return image


# the kinds of native_handle_words.obs: how many operations each has, and whether it can
# show a handle used after its close
HANDLE_WORD_KINDS = (("file", 4, True), ("reader", 7, True), ("pipe", 6, False), ("tcp", 7, True), ("tcp_server", 3, True),
                     ("tls", 4, False), ("tls_server", 2, False), ("dtls_server", 2, False), ("udp", 4, True),
                     ("http2", 2, False), ("http3", 2, False), ("mutex", 2, False), ("condition", 3, False),
                     ("thread", 1, True), ("library", 2, True))


def check_native_handle_words(obc, obr, env, bin_dir):
    # ---- 34c. a word that is not the object's own handle is a runtime error, in every JIT mode ----
    sys.path.insert(0, os.path.join(SCRIPT_DIR, "..", "..", "tools", "fuzz", "loader"))
    import concurrent.futures
    src = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "native_handle_words.obs")
    message = "Invalid native handle"
    library = any(os.path.exists(os.path.join(lib, "native", "libobjk_crypto" + ext)) for ext in (".dll", ".so", ".dylib")
                  for lib in (env.get("OBJECK_LIB_PATH", ""), os.path.join(bin_dir, "..", "lib")))
    with tempfile.TemporaryDirectory() as scratch:
        control = os.path.join(scratch, "native_handle_words.obe")
        rc, out, err = run([obc, "-src", src, "-opt", "s0", "-dest", control], env=env, cwd=bin_dir)
        check("native_handle_words compiles", rc == 0 and os.path.exists(control), (out + err).decode(errors="replace")[-300:])
        if rc != 0:
            return
        changed = os.path.join(scratch, "changed.obe")
        with open(changed, "wb") as f:
            f.write(obe_file_of(handle_word_image(obe_image_of(control))))

        def one(case):
            label, flags, kind, what, op, taken, image, k = case
            path = os.path.join(scratch, f"data{k}")
            with open(path + ".in", "wb") as f:
                f.write(b"line one\nline two\n")
            rc, out, err = run([obr] + flags + [image, kind, what, str(op), taken, path], env=env, cwd=bin_dir, timeout=60)
            later = b""
            if kind == "file" and os.path.exists(path + ".later"):
                with open(path + ".later", "rb") as f:
                    later = f.read()
            return case, rc, out, err.decode(errors="replace"), later

        cases = []
        for label, flags in (("the default JIT", []), ("--jit=off", ["--jit=off"]), ("--jit=1", ["--jit=1"])):
            for kind, ops, stale in HANDLE_WORD_KINDS:
                if kind == "library" and not library:
                    continue
                for op in range(ops):
                    cases.append((label, flags, kind, "stale", op, "handled", control, len(cases)))
                    for what in ("forged", "small", "negative", "other") + (("stale",) if stale else ()):
                        for taken in ("handled", "fatal"):
                            cases.append((label, flags, kind, what, op, taken, changed, len(cases)))
        with concurrent.futures.ThreadPoolExecutor(8) as pool:
            for (label, _, kind, what, op, taken, image, _), rc, out, err, later in pool.map(one, cases):
                detail = f"rc={rc} out={out[-120:]!r} err={err[-200:]!r}"
                if image == control:
                    # (the program as written closes and uses its own handles, which is no error)
                    check(f"native handles: {kind} {op} as written runs ({label})", rc == 0 and b"clean" in out, detail)
                elif taken == "handled":
                    check(f"native handles: {what} word in a {kind}, operation {op}, is an error a ?-> takes ({label})",
                          rc == 0 and b"recovered: " + message.encode() in out and b"still running" in out, detail)
                else:
                    check(f"native handles: {what} word in a {kind}, operation {op}, ends the program with the error ({label})",
                          rc == 1 and message in err and b"clean" not in out, detail)
                if kind == "file" and what == "stale" and image == changed and taken == "handled":
                    check(f"native handles: a closed file's word does not reach the file opened since (operation {op}, {label})",
                          later == b"", repr(later))


# What in a library's source says that an argument is a handle
LIBRARY_SOURCES = {
    "sdl": ("sdl/sdl.cpp", "sdl/sdl_handles.h"), "odbc": ("odbc/odbc.cpp",), "opencv": ("opencv/opencv.cpp",),
    "diags": ("diags/diags.cpp",),
    "onnx": ("onnx/eq/onnx.cpp", "onnx/eq/common.h", "onnx/eq/device_tensor.h", "onnx/eq/float16_entries.h"),
}


def library_handle_arguments(texts):
    """{exported function: the indexes of its arguments that are handles}, from the C++ source
    of a native library, and what looks like a handle and could not be placed."""
    text = "\n".join(texts)
    text = re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"^[ \t]*#[ \t]*define\b(?:[^\n]*\\\n)*[^\n]*", "", text, flags=re.M)
    functions, exported, unplaced = {}, set(), []
    for m in re.finditer(r"([^\n]*)\bvoid\s+(\w+)\s*\(\s*VMContext\s*&\s*(\w+)[^)]*\)\s*\{", text):
        depth, at = 1, m.end()
        while depth:
            depth += {"{": 1, "}": -1}.get(text[at], 0)
            at += 1
        functions[m[2]] = text[m.end():at]
        if "static" not in m[1]:
            exported.add(m[2])

    def indexes(name, seen=()):
        body, found = functions[name], []
        objects = dict(re.findall(r"APITOOLS_OBJECT(?:_REQUIRED)?\((\w+),\s*(\d+),", body))
        words = dict(re.findall(r"size_t\s+(\w+)\s*=\s*APITools_GetIntValue\(\w+,\s*(\d+)\)", body))
        def place(value):
            value = value.strip()
            got = re.match(r"APITools_Get(?:Int|Object)Value\(\w+,\s*(\d+)\)?$", value)
            index = got[1] if got else value if value.isdigit() else objects.get(value, words.get(value))
            if index is None:
                unplaced.append(f"{name}: {value}")
            else:
                found.append(int(index))
        for value in re.findall(r"(?:APITOOLS_ARG|APITOOLS_ARG_REQUIRED|APITOOLS_FIELD|APITOOLS_WORD)\((?:[^,()]*,){3}\s*([^;]*)\);", body):
            place(value)
        for value in re.findall(r"STATEMENT_ARG\(\w+,\s*(\d+)\)", body) + re.findall(r"SafeCallDiag\(\w+,\s*\w+,\s*(\d+)\)", body):
            place(value)
        for value in re.findall(r"(?:APITools_CloseHandle|SdlHandles::\w*Close\w*)\(\w+,\s*\w+,\s*([^;]*)\);", body):
            place(value)
        for called in re.findall(r"\b(\w+)\(\s*\w+\s*\);", body):
            if called in functions and called != name and called not in seen:
                found += indexes(called, seen + (name,))
        return found

    return {name: sorted(set(indexes(name))) for name in sorted(exported)}, unplaced


# The letter of library_handle_words.obs for the class each helper asks for ("o" is a class
# of the library itself). FloatMatrixRef is a class of ml.obl, which the program does not use.
LIBRARY_ARGUMENT_KINDS = {
    "INT": "i", "FLOAT": "f", "BOOL": "b", "CHAR": "c", "BYTE": "y", "STRING": "s", "INT_ARRAY": "I", "FLOAT_ARRAY": "F",
    "FLOAT_MATRIX": "n", "BOOL_ARRAY": "B", "CHAR_ARRAY": "C", "BYTE_ARRAY": "Y", "STRING_ARRAY": "S", "ANY_ARRAY": "I",
}
# the matrix library's own helpers that take an argument's index
LIBRARY_ARGUMENT_HELPERS = {
    "IntArg": "INT", "FloatArg": "FLOAT_ARRAY", "ByteArg": "BYTE_ARRAY", "IntArrArg": "INT_ARRAY", "SpFloatArg": "FLOAT_ARRAY",
    "SpIntArg": "INT_ARRAY", "SpMatrixArg": "FLOAT_MATRIX", "Docs": "STRING_ARRAY", "read_string_array": "STRING_ARRAY",
    "APITools_GetStringsValues": "STRING_ARRAY",
}
LIBRARY_ALL_SOURCES = dict(LIBRARY_SOURCES, crypto=("crypto/crypto.cpp",), lame=("lame/lame.cpp",),
                           ml=("matrix/matrix.cpp", "matrix/cnn_api.h", "matrix/sparse_api.h", "matrix/textvec_api.h"))


def library_argument_classes(texts):
    """{exported function: {argument index: letter}}, and the lines that read an argument
    whatever its class is, from the C++ source of a native library."""
    text = "\n".join(texts)
    text = re.sub(r"//[^\n]*|/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r"^[ \t]*#[ \t]*define\b(?:[^\n]*\\\n)*[^\n]*", "", text, flags=re.M)
    unchecked = [line.strip() for line in text.split("\n") if re.search(r"APITools_Get(?:ObjectValue|Array)\(\w+, ", line)
                 or "data_array[" in line and "context" in line]
    functions, exported = {}, set()
    for m in re.finditer(r"([^\n]*)\bvoid\s+(\w+)\s*\(\s*VMContext\s*&\s*(\w+)[^)]*\)\s*\{", text):
        depth, at = 1, m.end()
        while depth:
            depth += {"{": 1, "}": -1}.get(text[at], 0)
            at += 1
        functions[m[2]] = text[m.end():at]
        if re.search(r"dllexport|_EXPORT\b", text[max(0, m.start() - 80):m.start()] + m[1]):
            exported.add(m[2])

    def classes(name, seen=()):
        body, found = functions[name], {}
        def add(index, letter):
            found.setdefault(int(index), letter)
        for index, cls in re.findall(r"APITOOLS_OBJECT(?:_REQUIRED)?\(\w+,\s*(\d+),\s*L\"([^\"]*)\"", body):
            add(index, "i" if cls == "System.IntRef" else "o")
        for index, kind in re.findall(r"(?:APITOOLS_ARRAY(?:_REF|_HOLDER)?\(\w+|APITools_GetArray(?:Ref|Of)\(\w+|arg_array\(\w+),\s*(\d+),\s*APITOOLS_(\w+)", body):
            add(index, LIBRARY_ARGUMENT_KINDS[kind])
        for kind, index in re.findall(r"APITools_(?:Get|Set)(Int|Float|Bool|Char|Byte)Value\(\w+,\s*(\d+)", body):
            add(index, LIBRARY_ARGUMENT_KINDS[kind.upper()])
        for index in re.findall(r"APITools_Get(?:StringValue|Text)\(\w+,\s*(\d+)", body):
            add(index, "s")
        for helper, index in re.findall(r"\b(\w+)\(\w+,\s*(\d+)", body):
            if helper in LIBRARY_ARGUMENT_HELPERS:
                add(index, LIBRARY_ARGUMENT_KINDS[LIBRARY_ARGUMENT_HELPERS[helper]])
        for index in re.findall(r"APITOOLS_ARG(?:_REQUIRED)?\((?:[^,()]*,){3}\s*(\d+)\)|STATEMENT_ARG\(\w+,\s*(\d+)\)", body):
            add(index[0] or index[1], "i")
        for index in re.findall(r"SafeCallDiag\(\w+,\s*\w+,\s*(\d+)\)", body):
            add(index, "o")
        for called in re.findall(r"\b(\w+)\(\s*(?:\w+\s*,\s*)?context\b", body) + re.findall(r"SafeCallDiag\((\w+),", body):
            if called in functions and called != name and called not in seen:
                for index, letter in classes(called, seen + (name,)).items():
                    add(index, letter)
        return found

    return {name: classes(name) for name in sorted(exported)}, unchecked


def library_words(classes, changed=(), word="0"):
    """The words of a call's arguments: each of its class, but 'word' at the indexes in 'changed'."""
    letters = [classes.get(i, "i") for i in range(14)]
    return " ".join(word if i in changed else "n" if letter == "o" else letter for i, letter in enumerate(letters))


# Functions that show something, or open a camera, whatever the environment says: a
# window or a dialog would wait for somebody to close it. They are never called here;
# what is checked is that each leaves before it does so when an argument was refused.
LIBRARY_NOT_CALLED = {
    "sdl_window_show_simple_messagebox": "SDL_ShowSimpleMessageBox(", "sdl_display_video_init": "SDL_VideoInit(",
    "opencv_show_image": "cv::imshow(", "opencv_show_image_ms": "cv::imshow(",
    "opencv_new_video_capture": "new cv::VideoCapture(", "opencv_new_video_capture_prop": "new cv::VideoCapture(",
    "opencv_new_video_capture_id": "new cv::VideoCapture(", "opencv_new_video_capture_prop_id": "new cv::VideoCapture(",
    "opencv_open_id": "capture->open(", "opencv_open_id_pref": "capture->open(", "opencv_open_name": "capture->open(",
}
# and what makes one: any function with one of these is in the list above, or is SDL's own
# window, which its dummy driver makes without a display
LIBRARY_SHOWS = re.compile(r"MessageBox|SDL_VideoInit\(|cv::(?:imshow|namedWindow|waitKey|selectROI)|new cv::VideoCapture|->open\(|SDL_OpenURL|ShellExecute|SQL_DRIVER_(?:PROMPT|COMPLETE)")


def library_functions(texts):
    text = re.sub(r"//[^\n]*|/\*.*?\*/", "", "\n".join(texts), flags=re.S)
    functions = {}
    for m in re.finditer(r"\bvoid\s+(\w+)\s*\(\s*VMContext\s*&\s*\w+[^)]*\)\s*\{", text):
        depth, at = 1, m.end()
        while depth:
            depth += {"{": 1, "}": -1}.get(text[at], 0)
            at += 1
        functions[m[1]] = text[m.end():at]
    return functions


def windows_of(pid):
    """The titles and classes of the visible windows of a process (Windows only)."""
    import ctypes
    from ctypes import wintypes
    user32, found = ctypes.WinDLL("user32"), []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(window, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(window, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(window):
            title, cls = ctypes.create_unicode_buffer(200), ctypes.create_unicode_buffer(200)
            user32.GetWindowTextW(window, title, 200)
            user32.GetClassNameW(window, cls, 200)
            found.append(f"{cls.value} {title.value!r}")
        return True
    user32.EnumWindows(each, 0)
    return found


def run_unseen(cmd, env, cwd, timeout):
    """run(), with no display to show a window on; and one that is shown ends the program at once."""
    env = dict(env, SDL_VIDEODRIVER="dummy", SDL_AUDIODRIVER="dummy")
    for name in ("DISPLAY", "WAYLAND_DISPLAY"):
        env.pop(name, None)
    windows = []
    with tempfile.TemporaryFile() as out, tempfile.TemporaryFile() as err:
        p = subprocess.Popen(cmd, env=env, cwd=cwd, stdin=subprocess.DEVNULL, stdout=out, stderr=err)
        end = time.monotonic() + timeout
        while p.poll() is None:
            if os.name == "nt":
                windows = windows_of(p.pid)
            if windows or time.monotonic() > end:
                p.kill()
                p.wait()
                break
            time.sleep(0.01)
        out.seek(0)
        err.seek(0)
        text = err.read() + (b" OPENED A WINDOW: " + "; ".join(windows).encode() if windows else b"")
        return p.returncode, out.read(), text


def run_library_calls(obr, flags, program, library, listing, lines, env, bin_dir):
    """What came of each call in 'lines': {index: "error: ..", "nothing" or how the program ended}."""
    with open(listing, "w", newline="\n") as f:
        f.write("".join(line + "\n" for line in lines))
    results, at, ended = {}, 0, 0
    while at < len(lines) and ended < 400:
        rc, out, err = run_unseen([obr] + flags + [program, "libobjk_" + library, listing, str(at)], env, bin_dir, 60)
        for m in re.finditer(rb"^(\d+) (error: [^\r\n]*|nothing)", out, re.M):
            results[int(m[1])] = m[2].decode(errors="replace")
        if rc == 0 and out.rstrip().endswith(b"done"):
            break
        started = [int(k) for k in re.findall(rb"^(\d+)\r?$", out, re.M)]
        k = started[-1] if started else at
        results[k] = f"ended: rc={rc} {err[-150:]!r}"
        at, ended = k + 1, ended + 1
    return results


def library_texts(sources):
    texts = []
    for source in sources:
        with open(os.path.join(SCRIPT_DIR, "..", "..", "core", "lib", source), encoding="utf-8") as f:
            texts.append(f.read())
    return texts


def check_library_handle_words(obc, obr, env, bin_dir):
    # ---- 34d. a number that is no handle, passed to a native library, is a runtime error ----
    # ---- 34e. and so is an object of the wrong class ----
    src = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "library_handle_words.obs")
    lib_dir = env.get("OBJECK_LIB_PATH", "") or os.path.join(bin_dir, "..", "lib")
    modes = (("the default JIT", []), ("--jit=off", ["--jit=off"]), ("--jit=1", ["--jit=1"]))
    # a small number, the address of nothing, a negative one (not -1, which is "none"), and a
    # handle's own shape
    numbers = (7, 0x7FF612345678, -2, (1 << 62) | (12345 << 28) | 3)
    show = int(os.environ.get("OBJECK_TEST_SHOW", 6))
    with tempfile.TemporaryDirectory() as scratch:
        program = os.path.join(scratch, "library_handle_words.obe")
        rc, out, err = run([obc, "-src", src, "-opt", "s0", "-dest", program], env=env, cwd=bin_dir)
        check("library_handle_words compiles", rc == 0 and os.path.exists(program), (out + err).decode(errors="replace")[-300:])
        if rc != 0:
            return
        listing = os.path.join(scratch, "calls.txt")
        for library, sources in LIBRARY_ALL_SOURCES.items():
            texts = library_texts(sources)
            classes, unchecked = library_argument_classes(texts)
            # (a holder read again after a wait, whose class was asked before it)
            unchecked = [line for line in unchecked if line != "output_holder = APITools_GetArray(context, 0);"]
            check(f"library {library}: no argument is read whatever its class is", not unchecked, repr(unchecked[:5]))
            bodies = library_functions(texts)
            shows = [name for name, body in bodies.items() if LIBRARY_SHOWS.search(body) and name not in LIBRARY_NOT_CALLED]
            check(f"library {library}: what shows a window or a dialog is known to this check, and not called", not shows, repr(shows))
            late = [name for name, does in LIBRARY_NOT_CALLED.items() if name in bodies and
                    not 0 < bodies[name].find("APITOOLS_ARGS_OK;") < bodies[name].find(does)]
            check(f"library {library}: and it leaves before that when an argument was refused", not late, repr(late))
            for name in LIBRARY_NOT_CALLED:
                classes.pop(name, None)
            calls = []
            if library in LIBRARY_SOURCES:
                # an address must neither come in as a number nor go out as one
                raw = [line.strip() for line in "\n".join(texts).split("\n")
                       if re.search(r"\([\w:]+\s*\*\)\s*APITools_GetIntValue\(|\(SQLH\w+\)\s*APITools_GetIntValue\(", line)]
                check(f"library {library}: no argument is used as an address", not raw, repr(raw[:5]))
                functions, unplaced = library_handle_arguments(texts)
                check(f"library {library}: every handle is an argument this check can find", not unplaced, repr(unplaced[:5]))
                calls = [(name, index, number) for name, indexes in functions.items() if name in classes for index in indexes for number in numbers]
                check(f"library {library}: has functions that take handles", len(calls) > 0)
            if not any(os.path.exists(os.path.join(lib_dir, "native", f"libobjk_{library}{ext}")) for ext in (".dll", ".so", ".dylib")):
                print(f"  [SKIP] library {library}: not built here")
                continue

            # 34d: a handle inside an object of the library cannot be reached from here, as the
            # object is of the wrong class: 34e's error
            handles = [f"{name} {library_words(classes[name], (index,), str(number))}" for name, index, number in calls]
            # 34e: every argument wrong, then one at a time
            typed = {name: found for name, found in classes.items() if found}
            wrong = [(name, tuple(range(14)), word) for name in typed for word in ("j", "e")]
            single = [(name, (index,), "j") for name, found in typed.items() for index in sorted(found) if len(found) > 1]
            lines = [f"{name} {library_words(typed[name], changed, word)}" for name, changed, word in wrong + single]
            for label, flags in modes:
                if handles:
                    said = run_library_calls(obr, flags, program, library, listing, handles, env, bin_dir)
                    bad = {k: said.get(k) for k in range(len(calls)) if not (said.get(k) or "").startswith(
                        ("error: Invalid argument", "error: Invalid native handle") if classes[calls[k][0]].get(calls[k][1]) == "o" else "error: Invalid native handle")}
                    check(f"library {library}: {len(calls)} calls with a number that is no handle are errors ({label})", not bad,
                          f"{len(bad)} were not: " + "; ".join(f"{calls[k]}: {bad[k]}" for k in sorted(bad)[:show]))
                said = run_library_calls(obr, flags, program, library, listing, lines, env, bin_dir)
                # (an OpenGL function reads nothing, and does nothing, without a context)
                bad = {k: said.get(k) for k in range(len(wrong)) if not (said.get(k) or "").startswith("error: Invalid argument")
                       and not (said.get(k) == "nothing" and "objk_gl_loaded" in bodies[wrong[k][0]])}
                check(f"library {library}: {len(typed)} functions called with objects of the wrong class are errors ({label})", not bad,
                      f"{len(bad)} were not: " + "; ".join(f"{lines[k]}: {bad[k]}" for k in sorted(bad)[:show]))
                rest = range(len(wrong), len(lines))
                bad = {k: said.get(k) for k in rest if not (said.get(k) or "").startswith(("error: Invalid argument", "error: Invalid native handle", "nothing"))}
                quiet = sum(said.get(k) == "nothing" for k in rest)
                check(f"library {library}: {len(single)} calls with one argument of the wrong class, of which {quiet} did not get to read it, do no harm ({label})",
                      not bad, f"{len(bad)} did: " + "; ".join(f"{lines[k]}: {bad[k]}" for k in sorted(bad)[:show]))


def check_loader_refuses_changed(obc, obr, env, bin_dir):
    # ---- 34. the loader refuses a program changed after it was compiled, in every JIT mode ----
    import struct
    sys.path.insert(0, os.path.join(SCRIPT_DIR, "..", "..", "tools", "fuzz", "loader"))
    import obe_image
    src = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "loader_verify_control.obs")
    expected = b"loaded 36 4.000000 3.000000 2.000000 20.000000"
    modes = (("the default JIT", []), ("--jit=off", ["--jit=off"]), ("--jit=1", ["--jit=1"]))
    with tempfile.TemporaryDirectory() as scratch:
        for opt in ("s0", "s3"):
            control = os.path.join(scratch, f"loader_verify_control_{opt}.obe")
            rc, out, err = run([obc, "-src", src, "-opt", opt, "-dest", control], env=env, cwd=bin_dir)
            check(f"loader_verify_control compiles at -opt {opt}", rc == 0 and os.path.exists(control),
                  err.decode(errors="replace")[-300:])
            if rc != 0:
                continue
            image = obe_image_of(control)

            # the controls: the program as compiled, repacked by this check, runs in every mode
            repacked = os.path.join(scratch, "repacked.obe")
            with open(repacked, "wb") as f:
                f.write(obe_file_of(image))
            for label, flags in modes:
                rc, out, err = run([obr] + flags + [repacked], env=env, cwd=bin_dir)
                check(f"the unchanged control runs with {label} (-opt {opt})", rc == 0 and expected in out,
                      f"rc={rc} out={out[-200:]!r} err={err[-300:]!r}")
            verify_env = dict(env)
            verify_env["OBJECK_VERIFY_ONLY"] = "1"
            rc, out, err = run([obr, repacked], env=verify_env, cwd=bin_dir)
            check(f"OBJECK_VERIFY_ONLY=1 loads the control and does not run it (-opt {opt})",
                  rc == 0 and not out.strip() and not err.strip(), f"rc={rc} out={out[-200:]!r} err={err[-300:]!r}")

            try:
                cases = changed_program_cases(image)
            except (RuntimeError, StopIteration, struct.error) as e:
                check(f"the control program offers every shape the cases change (-opt {opt})", False, repr(e))
                continue
            for about, message, case in cases:
                path = os.path.join(scratch, "changed.obe")
                with open(path, "wb") as f:
                    f.write(obe_file_of(case))
                rc, out, err = run([obr, path], env=verify_env, cwd=bin_dir, timeout=60)
                text = err.decode(errors="replace")
                check(f"the loader refuses {about} (-opt {opt}, load only)", loader_refused(rc, text, message),
                      f"rc={rc} err={text[-300:]!r}")
                for label, flags in modes:
                    rc, out, err = run([obr] + flags + [path], env=env, cwd=bin_dir, timeout=60)
                    text = err.decode(errors="replace")
                    check(f"the loader refuses {about} (-opt {opt}, {label})",
                          loader_refused(rc, text, message) and expected not in out, f"rc={rc} err={text[-300:]!r}")

            # Safe, and nothing the compiler writes: a math call on a literal. Compiled code
            # read the literal's address as an offset from its frame.
            _, classes, _ = obe_image.parse(image)
            c, start = [(c, m[1]) for c in classes for m in c["methods"] if m[0].startswith("LoaderVerifyControl:Mean")][0]
            code = obe_image.method_code(image, start, c["debug"])[1]
            div = [at for which, at, _ in code if which == obe_image.OP["DIV_FLOAT"]]
            check(f"the control divides by a literal (-opt {opt})", len(div) == 1, repr(div))
            for name in ("POW_FLOAT", "ATAN2_FLOAT", "MOD_FLOAT") if len(div) == 1 else ():
                path = os.path.join(scratch, "math.obe")
                with open(path, "wb") as f:
                    f.write(obe_file_of(image[:div[0]] + bytes([obe_image.OP[name]]) + image[div[0] + 1:]))
                said = [run([obr] + flags + [path], env=env, cwd=bin_dir, timeout=60) for _, flags in modes]
                check(f"{name} on a literal is the same in every JIT mode (-opt {opt})",
                      all(rc == 0 for rc, _, _ in said) and len({out for _, out, _ in said}) == 1 and said[0][1].strip(),
                      repr([(rc, out[-60:]) for rc, out, _ in said]))

            # Safe too: code that nothing reaches takes from an empty stack. Compiled code
            # was made of it all the same, from a value that was not there.
            c, start = [(c, m[1]) for c in classes for m in c["methods"] if m[0].startswith("LoaderVerifyControl:Low")][0]
            code = obe_image.method_code(image, start, c["debug"])[1]
            path = os.path.join(scratch, "unreached.obe")
            with open(path, "wb") as f:
                f.write(obe_file_of(with_instructions(image, code, len(code) - 1, [("RTRN",), ("STOR_INT_VAR", 0, -3498), ("ADD_INT",)])))
            for label, flags in modes:
                rc, out, err = run([obr] + flags + [path], env=env, cwd=bin_dir, timeout=60)
                check(f"code that nothing reaches does not matter (-opt {opt}, {label})", rc == 0 and expected in out,
                      f"rc={rc} out={out[-200:]!r} err={err[-300:]!r}")

            # A virtual call whose override is gone: the walk up the receiver's classes
            # ends at the declaration, which has no body to run. Renaming Square's Area
            # (one letter of its record's name) leaves Shape's declaration the only match.
            name = b"Square:Area:"
            at = image.find(name)
            if at < 0 or image.find(name, at + 1) >= 0:
                check(f"the control has one Square:Area record (-opt {opt})", False, "not found, or found twice")
                continue
            renamed = image[:at] + b"Square:Arez:" + image[at + len(name):]
            path = os.path.join(scratch, "renamed.obe")
            with open(path, "wb") as f:
                f.write(obe_file_of(renamed))
            for label, flags in modes:
                rc, out, err = run([obr] + flags + [path], env=env, cwd=bin_dir, timeout=60)
                text = err.decode(errors="replace")
                check(f"a virtual call with no override stops with a message, not a crash (-opt {opt}, {label})",
                      rc == 1 and "Invalid virtual call" in text and "has no body" in text and expected not in out,
                      f"rc={rc} err={text[-300:]!r}")


        # A thread whose Run is gone: the walk ends at Thread's declaration of it, which
        # has no body. The VM started the thread in it and read past its instructions.
        src = os.path.join(scratch, "thread_run.obs")
        with open(src, "w") as f:
            f.write("use System.Concurrency;\nclass Worker from Thread {\n  New() { Parent(); }\n"
                    "  method : public : Run(param : System.Base) ~ Nil { \"ran\"->PrintLine(); }\n}\n"
                    "class ThreadRun { function : Main(args : String[]) ~ Nil {\n"
                    "  worker := Worker->New(); worker->Execute(Nil); worker->Join(); } }\n")
        dest = os.path.join(scratch, "thread_run.obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check("thread_run compiles", rc == 0 and os.path.exists(dest), (out + err).decode(errors="replace")[-300:])
        if rc == 0:
            image = obe_image_of(dest)
            name = b"Worker:Run:"
            check("thread_run has one Worker:Run record", image.count(name) == 1, str(image.count(name)))
            for about, case, message in (("as compiled", image, None),
                                         ("with its Run renamed", image.replace(name, b"Worker:Ruz:"), "no Run method")):
                with open(dest, "wb") as f:
                    f.write(obe_file_of(case))
                for label, flags in modes:
                    rc, out, err = run([obr] + flags + [dest], env=env, cwd=bin_dir, timeout=60)
                    text = err.decode(errors="replace")
                    check(f"a thread {about} {'runs' if message is None else 'stops with a message, not a crash'} ({label})",
                          (rc == 0 and b"ran" in out) if message is None else (rc == 1 and message in text and b"ran" not in out),
                          f"rc={rc} out={out[-100:]!r} err={text[-300:]!r}")

        # Clearing a Nil array: a runtime error with the usual message, where the four
        # ZERO_*_ARY handlers (and the JIT's callback) read the array's length unchecked.
        src = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "nil_array_clear.obs")
        dest = os.path.join(scratch, "nil_array_clear.obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check("nil_array_clear compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc == 0:
            for label, flags in modes:
                rc, out, err = run([obr] + flags + [dest], env=env, cwd=bin_dir, timeout=60)
                text = err.decode(errors="replace")
                check(f"clearing a Nil array is a runtime error, not a crash ({label})",
                      rc == 1 and b"cleared 0" in out and b"not reached" not in out and
                      "Attempting to dereference a 'Nil' memory instance" in text,
                      f"rc={rc} out={out[-100:]!r} err={text[-200:]!r}")


def check_nil_trap_receiver(obc, obr, env, bin_dir):
    # ---- 41. a trap-bodied library method given Nil is a runtime error, not a crash ----
    modes = (("the default JIT", []), ("--jit=off", ["--jit=off"]), ("--jit=1", ["--jit=1"]))
    receivers = ("select", "hash", "serialize", "serialize_object", "deserialize", "deserialize_array",
                 "timer", "file", "tls", "library_unload", "library_call")
    arguments = ("argument_full_name", "argument_resolve", "argument_command")
    with tempfile.TemporaryDirectory() as scratch:
        src = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "nil_trap_receiver.obs")
        dest = os.path.join(scratch, "nil_trap_receiver.obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check("nil_trap_receiver compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc == 0:
            for label, flags in modes:
                rc, out, err = run([obr] + flags + [dest, "control"], env=env, cwd=bin_dir, timeout=60)
                check(f"nil_trap_receiver: the same calls on real objects run ({label})",
                      rc == 0 and b"abc" in out and b"control done" in out,
                      f"rc={rc} out={out[-100:]!r} err={err[-200:]!r}")
                for case in receivers:
                    rc, out, err = run([obr] + flags + [dest, case], env=env, cwd=bin_dir, timeout=60)
                    text = err.decode(errors="replace")
                    check(f"a trap method on a Nil receiver is a runtime error, not a crash ({case}, {label})",
                          rc == 1 and b"before " + case.encode() in out and b"not reached" not in out and
                          "Attempting to dereference a 'Nil' memory instance" in text,
                          f"rc={rc} out={out[-100:]!r} err={text[-200:]!r}")
                for case in arguments:
                    rc, out, err = run([obr] + flags + [dest, case], env=env, cwd=bin_dir, timeout=60)
                    check(f"a trap function given a Nil argument returns Nil, not a crash ({case}, {label})",
                          rc == 0 and b"before " + case.encode() in out and b"returned Nil" in out,
                          f"rc={rc} out={out[-100:]!r} err={err[-200:]!r}")

    # every public trap-bodied method of lang.obs, on a Nil receiver and with each
    # reference argument Nil: see check_nil_trap_probe.py, which also runs alone
    import check_nil_trap_probe
    failures, summary = check_nil_trap_probe.probe(obc, obr, env, bin_dir)
    check("no trap-bodied library method crashes or hangs when given Nil" + (f" ({summary})" if summary else ""),
          not failures, f"{len(failures)} failure(s): " + "; ".join(failures[:8]))


def check_error_exit_with_threads(obc, obr, env, bin_dir):
    # ---- 35. the main thread's exception with other threads running -------------------
    src = os.path.join(SCRIPT_DIR, "vm_error_exit_with_threads.obs")
    with tempfile.TemporaryDirectory() as scratch:
        dest = os.path.join(scratch, "vm_error_exit_with_threads.obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check("error-with-threads fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc != 0:
            return
        line = b">>> virtual machine: internal error: deliberate test exception with threads running <<<"
        # more runs interpreted: that is where the exception reaches Execute's catch, and the
        # crash it guards against showed in about one run in forty
        for label, flags, runs in (("jit=off", ["--jit=off"], 100), ("default", [], 25), ("jit=1", ["--jit=1"], 25)):
            wrong = []
            for _ in range(runs):
                rc, out, err = run([obr] + flags + [dest], env=env, cwd=bin_dir, timeout=120)
                # Execute returns -1 on this path: 1 from the POSIX entry point, -1 on
                # Windows; the JIT's bridge exits 1 on both. A crash is neither.
                plain = rc == 1 or (os.name == "nt" and rc in (-1, 0xFFFFFFFF))
                if not (plain and b"before" in out and b"after" not in out and line in err):
                    wrong.append(f"rc={rc} out={out[-60:]!r} stderr={err.decode(errors='replace')[-200:]!r}")
            check(f"an exception on the main thread with four threads running ends the program by "
                  f"status, {runs} runs in {runs} ({label})", not wrong, f"{len(wrong)} run(s): {wrong[:2]}")


def address_space_limit_usable():
    """None when a child process can be started under a lowered RLIMIT_AS, else the reason it
    cannot. Darwin refuses the call (setrlimit raises "current limit exceeds maximum limit"),
    Windows has no such limit, and a container may forbid it. Asked once, of a throwaway child,
    so that the check below is skipped with a line instead of ending the whole script."""
    if os.name == "nt" or sys.platform == "darwin":
        return "RLIMIT_AS not enforced on this platform"
    try:
        import resource

        def apply():
            resource.setrlimit(resource.RLIMIT_AS, (1 << 30, 1 << 30))
        p = subprocess.run([sys.executable, "-c", "pass"], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                           timeout=60, preexec_fn=apply)
    except (ImportError, AttributeError, ValueError, OSError, subprocess.SubprocessError) as e:
        return f"RLIMIT_AS cannot be set here: {type(e).__name__}: {e}"
    return None if p.returncode == 0 else f"a child under RLIMIT_AS did not start (exit {p.returncode})"


def check_startup_memory_limit(obc, obr, env, bin_dir):
    # ---- 36. the main thread's stacks under an address-space limit --------------------
    reason = address_space_limit_usable()
    if reason:
        print(f"  [SKIP] startup under an address-space limit ({reason})")
        return
    import resource
    with tempfile.TemporaryDirectory() as scratch:
        src = os.path.join(scratch, "startup_limit.obs")
        with open(src, "w") as f:
            f.write('class StartupLimit { function : Main(args : String[]) ~ Nil { "started"->PrintLine(); } }\n')
        dest = os.path.join(scratch, "startup_limit.obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
        check("startup-limit fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc != 0:
            return

        def limited(megabytes):
            def apply():
                resource.setrlimit(resource.RLIMIT_AS, (megabytes << 20, megabytes << 20))
            try:
                p = subprocess.run([obr, "--call-depth=1048576", dest], cwd=bin_dir, env=env, stdout=subprocess.PIPE,
                                   stderr=subprocess.PIPE, timeout=120, preexec_fn=apply)
            except subprocess.TimeoutExpired:
                return -999, b"", b"<timed out>"
            except (ValueError, OSError, subprocess.SubprocessError) as e:
                # the limit could not be applied to this child: not the VM's doing
                return None, b"", f"{type(e).__name__}: {e}".encode()
            return p.returncode, p.stdout, p.stderr

        ran = refused = 0
        wrong = []
        for megabytes in range(96, 1537, 16):
            rc, out, err = limited(megabytes)
            if rc is None:
                print(f"  [SKIP] startup under an address-space limit (the limit could not be applied at "
                      f"{megabytes} MB: {err.decode(errors='replace')})")
                return
            if rc == 0 and out.strip() == b"started":
                ran += 1
            elif rc == 1 and err.startswith(b">>> ") and b"terminate called" not in err:
                # the VM's own line: the stacks' "out of memory", or the collector's when
                # the limit is below the nursery ("Failed to allocate young generation region")
                refused += 1
            else:
                wrong.append(f"{megabytes} MB: rc={rc} out={out[-40:]!r} stderr={err.decode(errors='replace')[-200:]!r}")
        check("under every address-space limit the VM runs the program or refuses with a line of its own and exits 1",
              not wrong, f"{len(wrong)} limit(s): {wrong[:3]}")
        # the sweep is only a test while it crosses the boundary: both outcomes must occur. A
        # system that accepts the limit and does not enforce it starts every run: that is said,
        # not counted as the VM's failure.
        if not wrong and refused == 0 and not sys.platform.startswith("linux"):
            print("  [SKIP] the limits swept refuse nothing (RLIMIT_AS not enforced on this platform)")
        else:
            check("the limits swept include ones too small to start and ones large enough to run",
                  ran > 0 and refused > 0, f"ran={ran} refused={refused}")


def check_address_int_array(obc, obr, env, bin_dir):
    # ---- 31. an Int[] element equal to an object's address survives a collection -----
    src = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "gc_address_int_array.obs")
    hooks_env = dict(env)
    hooks_env["OBJECK_GC_TEST_HOOKS"] = "1"
    conservative_env = dict(hooks_env)
    conservative_env["OBJECK_GC_ROOTS"] = "conservative"
    for opt in ("s0", "s3"):
        dest = os.path.join(SCRIPT_DIR, "vm_flag_fixtures", "gc_address_int_array_" + opt + ".obe")
        rc, out, err = run([obc, "-src", src, "-dest", dest, "-opt", opt], env=env, cwd=bin_dir)
        check(f"gc_address_int_array compiles at -opt {opt}", rc == 0 and os.path.exists(dest),
              err.decode(errors="replace")[-300:])
        if rc != 0:
            continue

        for label, jit in (("interpreted", "--jit=off"), ("compiled", "--jit=1")):
            flags = [jit, "--nursery=64k"]
            rc, out, err = run([obr] + flags + [dest], env=hooks_env, cwd=SCRIPT_DIR, timeout=300)
            check(f"no Int[] element holding an object's address is rewritten {label} at -opt {opt}",
                  rc == 0 and b"PASS: no Int[] element" in out, f"rc={rc} out={out[-200:]!r}")

            rc, out, err = run([obr] + flags + [dest], env=conservative_env, cwd=SCRIPT_DIR, timeout=300)
            check(f"the old guess rewrites an Int[] element holding an object's address (negative control, {label}, -opt {opt})",
                  rc == 1 and b"FAIL: " in out and b"changed by a collection" in out,
                  f"rc={rc} out={out[-200:]!r}")

        rc, out, err = run([obr, "--jit=off", "--nursery=64k", dest], env=env, cwd=SCRIPT_DIR, timeout=300)
        check(f"the hook is inert without OBJECK_GC_TEST_HOOKS for gc_address_int_array (-opt {opt})",
              rc == 2 and b"returned 0" in out, f"rc={rc} out={out[-200:]!r}")


def check_call_depth(obc, obr, env, bin_dir):
    # ---- 16. the call depth ---------------------------------------------------------
    src = os.path.join(SCRIPT_DIR, "vm_call_depth_limit.obs")
    dest = os.path.join(SCRIPT_DIR, "vm_call_depth_limit.obe")
    rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
    check("call-depth fixture compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc != 0:
        return

    modes = (("jit=off", ["--jit=off"]), ("default", []), ("jit=1", ["--jit=1"]))

    def exceeded(rc, out, err, label, what):
        text = err.decode(errors="replace")
        lines = [l.strip() for l in text.splitlines() if "call stack bounds" in l]
        detail = f"rc={rc} lines={lines!r} out={out[-120:]!r} stderr={text[-300:]!r}"
        check(f"{what} ends with the call-stack line ({label})", lines == [CALL_DEPTH_LINE] and b"reached" not in out, detail)
        check(f"{what} exits 1, not by a signal ({label})", rc == 1, detail)
        return text

    # the flag, and the variable, set the maximum
    bad_env = dict(env)
    bad_env["OBJECK_CALL_DEPTH"] = "deep"
    set_env = dict(env)
    set_env["OBJECK_CALL_DEPTH"] = "300"
    for label, flags in modes:
        rc, out, err = run([obr, "--call-depth=300"] + flags + [dest, "290"], env=env, cwd=bin_dir)
        check(f"--call-depth=300 runs a 290-frame recursion ({label})",
              rc == 0 and b"reached 290 of 300" in out, f"rc={rc} out={out[-120:]!r} stderr={err[-300:]!r}")
        rc, out, err = run([obr, "--call-depth=300"] + flags + [dest, "310"], env=env, cwd=bin_dir)
        exceeded(rc, out, err, label, "--call-depth=300: a 310-frame recursion")
        rc, out, err = run([obr] + flags + [dest, "290"], env=set_env, cwd=bin_dir)
        check(f"OBJECK_CALL_DEPTH=300 sets the maximum ({label})",
              rc == 0 and b"reached 290 of 300" in out, f"rc={rc} out={out[-120:]!r} stderr={err[-300:]!r}")
        rc, out, err = run([obr] + flags + [dest, "310"], env=set_env, cwd=bin_dir)
        exceeded(rc, out, err, label, "OBJECK_CALL_DEPTH=300: a 310-frame recursion")

    rc, out, err = run([obr, dest, "10"], env=bad_env, cwd=bin_dir)
    check("OBJECK_CALL_DEPTH=deep is refused with a message naming the range",
          rc != 0 and b"OBJECK_CALL_DEPTH: expected a number of frames from 256 to 1048576" in err,
          f"rc={rc} stderr={err[-200:]!r}")
    rc, out, err = run([obr, "--call-depth=300", dest, "10"], env=bad_env, cwd=bin_dir)
    check("--call-depth wins over OBJECK_CALL_DEPTH (a bad variable is not read when the flag is given)",
          rc == 0 and b"reached 10 of 300" in out, f"rc={rc} stderr={err[-200:]!r}")

    # the default maximum: deep enough for real recursion, and enforced
    for label, flags in modes:
        rc, out, err = run([obr] + flags + [dest, "10000", "thread"], env=env, cwd=bin_dir)
        check(f"the default maximum holds a 10,000-frame recursion in a spawned thread ({label})",
              rc == 0 and b"reached 10000 of 16384" in out, f"rc={rc} out={out[-120:]!r} stderr={err[-300:]!r}")
        rc, out, err = run([obr] + flags + [dest, "20000"], env=env, cwd=bin_dir)
        text = exceeded(rc, out, err, label, "a 20,000-frame recursion at the default maximum")
        unwind = [l for l in text.splitlines() if "method: pos=" in l]
        check(f"its listing shows the ends of the stack and counts the rest ({label})",
              0 < len(unwind) <= 50 and "frame(s) not shown" in text, f"{len(unwind)} frame lines: {text[-400:]!r}")

    rc, out, err = run([obr, "--jit=off", dest, "16000"], env=env, cwd=bin_dir)
    check("the default maximum holds a 16,000-frame interpreted recursion",
          rc == 0 and b"reached 16000 of 16384" in out, f"rc={rc} out={out[-120:]!r} stderr={err[-300:]!r}")

    # the collector marks and relocates what 10,000 frames hold
    verify_env = dict(env)
    verify_env["OBJECK_GC_VERIFY"] = "1"
    for label, flags in modes:
        rc, out, err = run([obr, "--nursery=256k"] + flags + [dest, "hold", "10000"], env=verify_env, cwd=bin_dir)
        m = re.search(rb"held (\d+) of 10000 intact after (\d+) minor", out)
        check(f"10,000 frames holding objects survive minor collections under the heap verifier ({label})",
              rc == 0 and m is not None and m.group(1) == b"10001" and int(m.group(2)) > 0,
              f"rc={rc} out={out[-160:]!r} stderr={err[-300:]!r}")

    # a larger maximum: a spawned thread's native stack is sized for it
    for label, flags in modes:
        rc, out, err = run([obr, "--call-depth=100000"] + flags + [dest, "60000", "thread"], env=env, cwd=bin_dir)
        check(f"--call-depth=100000 runs a 60,000-frame recursion in a spawned thread ({label})",
              rc == 0 and b"reached 60000 of 100000" in out, f"rc={rc} out={out[-120:]!r} stderr={err[-300:]!r}")


def check_nursery_and_gc_stats(obc, obr, env, bin_dir, obe, base):
    # ---- 10. the nursery knob and the GC statistics -----------------------------
    def detail(rc, out, err):
        return f"rc={rc} out={out[-160:]!r} stderr={err.decode(errors='replace')[-300:]!r}"

    for size in ("256k", "64m"):
        rc, out, err = run([obr, f"--nursery={size}", obe], env=env, cwd=bin_dir)
        check(f"--nursery={size} is accepted and the program prints what the default run printed",
              rc == 0 and out == base, detail(rc, out, err))

    bad_env = dict(env)
    bad_env["OBJECK_NURSERY"] = "2x"
    rc, out, err = run([obr, obe], env=bad_env, cwd=bin_dir)
    check("OBJECK_NURSERY=2x is refused with a message naming the range",
          rc != 0 and b"OBJECK_NURSERY: expected <number>(k|m) from 64k to 128m" in err, detail(rc, out, err))
    rc, out, err = run([obr, "--nursery=256k", obe], env=bad_env, cwd=bin_dir)
    check("--nursery wins over OBJECK_NURSERY (a bad variable is not read when the flag is given)",
          rc == 0 and out == base, detail(rc, out, err))

    knob_src = os.path.join(SCRIPT_DIR, "gc_nursery_knob.obs")
    knob_obe = os.path.join(SCRIPT_DIR, "gc_nursery_knob.obe")
    rc, out, err = run([obc, "-src", knob_src, "-dest", knob_obe], env=env, cwd=bin_dir)
    check("nursery fixture compiles", rc == 0 and os.path.exists(knob_obe), err.decode(errors="replace")[-300:])
    if rc != 0:
        return

    # The fixture's collection counters are on STDERR: they depend on when a
    # collection lands, so run_differential.py compared them across -opt levels
    # and JIT modes and reported the fixture as divergent. Its stdout is the
    # stable PASS line; everything counted is read from stderr here.
    def minor_of(err):
        m = re.search(rb"^minor=(\d+)\s*$", err, re.M)
        return int(m.group(1)) if m else None

    small_env = dict(env)
    small_env["OBJECK_NURSERY"] = "256k"
    stats_env = dict(env)
    stats_env["OBJECK_GC_STATS"] = "1"
    runs = {}
    for label, flags, run_env in (("default", [], env),
                                  ("--nursery=256k", ["--nursery=256k"], env),
                                  ("OBJECK_NURSERY=256k", [], small_env),
                                  ("--nursery=256k --jit=1", ["--nursery=256k", "--jit=1"], env),
                                  ("--nursery=256k with OBJECK_GC_STATS=1", ["--nursery=256k"], stats_env)):
        rc, out, err = run([obr] + flags + [knob_obe], env=run_env, cwd=bin_dir)
        runs[label] = (rc, out, err)
        check(f"nursery fixture passes its own checks ({label})",
              rc == 0 and b"PASS: nursery knob and GC stats" in out and minor_of(err) is not None,
              detail(rc, out, err))

    default_minor = minor_of(runs["default"][2])
    for label in ("--nursery=256k", "OBJECK_NURSERY=256k", "--nursery=256k --jit=1"):
        small_minor = minor_of(runs[label][2])
        check(f"a 256k nursery runs more minor collections than the default ({label}: "
              f"{small_minor} vs {default_minor})",
              small_minor is not None and default_minor is not None and small_minor > default_minor,
              f"small={small_minor} default={default_minor}")
    check("the fixture reports the 256k limit as runtime.gc.nursery.capacity",
          b"nursery capacity=262144" in runs["--nursery=256k"][2], runs["--nursery=256k"][2][-200:])

    rc, out, err = runs["--nursery=256k with OBJECK_GC_STATS=1"]
    fields = ("minor", "major", "pauses", "pause_p50_us", "pause_p95_us", "pause_max_us",
              "promoted_objects", "promoted_bytes", "peak_rss_bytes")
    line = re.search(rb"^\[gc-stats\] (.*)$", err, re.M)
    values = {}
    if line:
        for key, value in re.findall(rb"(\w+)=(-?\d+)", line.group(1)):
            values[key.decode()] = int(value)
    check("OBJECK_GC_STATS=1 prints a [gc-stats] line on stderr with every field",
          line is not None and all(f in values for f in fields), detail(rc, out, err))
    if line is not None and all(f in values for f in fields):
        printed_minor = minor_of(err) or 0
        check("the summary's counts cover what the program saw (minor >= its runtime.gc.minor > 0, "
              "one pause per collection)",
              values["minor"] >= printed_minor > 0 and values["pauses"] == values["minor"] + values["major"],
              str(values))
        check("the summary's pauses are ordered: 0 <= p50 <= p95 <= max",
              0 <= values["pause_p50_us"] <= values["pause_p95_us"] <= values["pause_max_us"], str(values))
        check("the summary reports promoted bytes and a peak RSS",
              values["promoted_bytes"] > 0 and values["promoted_objects"] > 0 and values["peak_rss_bytes"] > 0,
              str(values))
    rc, out, err = runs["default"]
    check("without OBJECK_GC_STATS there is no summary line (control)", b"[gc-stats]" not in err,
          err.decode(errors="replace")[-200:])

    # Collection correctness when minor GCs are frequent. The regression runner
    # cannot pass VM flags per test, so the minor-GC stress fixtures run here, at
    # two small nursery sizes: which allocation a collection lands on depends on the
    # size, and obj_size_layout lost objects at 128k and 256k but not at 384k -- a
    # zero-field object that was the last allocation before a collection (its address
    # equalled the young offset) and a closure capture copied just before one.
    for name in NURSERY_STRESS_TESTS:
        src = os.path.join(SCRIPT_DIR, name + ".obs")
        dest = os.path.join(SCRIPT_DIR, name + ".obe")
        cmd = [obc, "-src", src, "-lib", "cipher,collect,xml,json", "-opt", "s3", "-dest", dest]
        rc, out, err = run(cmd, env=env, cwd=bin_dir)
        check(f"{name} compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
        if rc != 0:
            continue
        for size in NURSERY_STRESS_SIZES:
            for label, flags in (("jit=off", ["--jit=off"]), ("jit=1", ["--jit=1"])):
                rc, out, err = run([obr, f"--nursery={size}"] + flags + [dest], env=env, cwd=bin_dir, timeout=600)
                check(f"{name} passes with --nursery={size} ({label})",
                      rc == 0 and b"PASS" in out and b"FAIL" not in out, detail(rc, out, err))

    # Thread exits overlapping collections. A thread whose entry method returned
    # left its monitor registered (current frame null) after it left the
    # stop-the-world count; a collection another thread ran in that window
    # dereferenced the null frame on a mark thread (SIGSEGV, no output). One run
    # rarely lands in the window, so loop the fixture; a 256k nursery puts a
    # collection in nearly every exit window.
    #
    # PINNING IS WHAT GIVES THIS LOOP ITS POWER. The window is only wide enough
    # to hit when the exiting thread is descheduled between leaving the
    # stop-the-world count and unregistering its monitor, which needs more
    # runnable threads than CPUs. Measured on a 32-thread box against the
    # pre-fix obr, pinned to two CPUs: 8 SIGSEGVs in 3600 runs, and 7 in 2200 in
    # an independent set -- 15 in 5800 together, 0.26%. Unpinned on the same box:
    # 0 in 900, and 0 in 600 on Windows. The stress probe found the original
    # crash on a 2-core runner for the same reason.
    #
    # Two ways to get there, and the loop takes whichever the host allows.
    # Where taskset exists, confine each run to two CPUs: that is the measured
    # configuration above, so it stays exactly as it was. macOS has no
    # per-process affinity to borrow, so instead of giving the run fewer CPUs,
    # give the host more threads: run several copies at once until the fixture's
    # threads outnumber the CPUs by about 3x. Same starvation from the other
    # end, nothing needed from the platform, and 5.7x less wall time than the
    # sequential loop it replaces (9.4s against 53.7s for both modes).
    #
    # MEASURED pre-fix against this fixture at --nursery=256k:
    #   Linux x64, pinned to 2 CPUs ......... 15 / 5800   (0.26%)
    #   macOS arm64, 6 copies on 14 CPUs .... 11 / 10000  (0.11%)  <- oversubscribed
    #   Linux x64, sequential unpinned ....... 0 / 900
    #   Windows x64, 12 copies on 32 CPUs .... 0 / 8000
    #   Windows x64, PINNED to 2 CPUs ........ 0 / 8000
    #   Windows x64, sequential .............. 0 / 2000
    # Oversubscription recovers real power on macOS arm64, within a factor of two
    # or three of pinning, on a box where the sequential loop had none. The same
    # arm64 run with the fixed VM: 0 / 10000, 95% upper bound 0.03%. Under equal
    # rates all 11 events landing in one arm is p < 0.001, assuming nothing about
    # the underlying rate.
    #
    # WINDOWS IS THE PLATFORM, NOT THE TECHNIQUE, and an earlier version of this
    # comment had the reason wrong. Windows DOES have per-process affinity --
    # `start /affinity 3`, and children inherit the mask -- so the claim that it
    # had none to borrow was simply false. Pinned to the same two CPUs as the
    # Linux configuration, it measured 0 in 8000. Oversubscribed, 0 in 8000.
    # 18000 runs, zero failures of any kind, against P(0 | Linux's 0.26%) = 9e-10
    # and P(0 | macOS's 0.15%) = 6.1e-06. Windows is statistically incompatible
    # with both other platforms in both configurations, so nothing this loop can
    # do recovers power there and spending 4x the wall time to pin buys none.
    # A plausible mechanism, untested: 3x oversubscription on 32 CPUs is not 3x
    # on 14, because a descheduled thread on a 32-way box is likelier to be
    # picked up promptly by a near-idle core. That predicts the loop may regain
    # power on a 2-4 core CI runner, which is worth checking before trusting the
    # Windows CI leg for this bug.
    #
    # The defect itself is a plain unguarded null dereference in
    # platform-independent C++. A clean Windows run means THIS CONFIGURATION did
    # not reproduce; it says nothing about whether the bug is there.
    #
    # All 11 crashes are one signature -- SIGSEGV at address 0x20, which on LP64
    # is StackFrame::jit_mem read through a null cur_frame, the line the guard
    # wraps -- with an exiting thread in UnregisterMutator and a collection in
    # CollectMinor. The rate is also mode-dependent in the direction the
    # mechanism predicts: jit=1 runs are faster (0.25s vs 0.42s) and fail more
    # often (0.14% vs 0.08%), because more thread turnover per unit time means
    # more teardown windows, and the window is at teardown.
    #
    # Windows is the outlier: it does not reproduce even PINNED, so its scheduler
    # does not produce the interleaving. That is a statement about Windows, not
    # about the technique. Either way a clean run means THIS CONFIGURATION did
    # not reproduce -- never that the platform is immune.
    name = MT_NURSERY_LOOP_TEST
    src = os.path.join(SCRIPT_DIR, name + ".obs")
    dest = os.path.join(SCRIPT_DIR, name + ".obe")
    rc, out, err = run([obc, "-src", src, "-lib", "cipher,collect,xml,json", "-opt", "s3", "-dest", dest],
                       env=env, cwd=bin_dir)
    check(f"{name} compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    if rc == 0:
        pin = mt_cpu_pin_prefix()
        workers = 1 if pin else mt_oversubscribe_workers()
        if pin:
            how = "pinned to 2 CPUs"
        elif workers > 1:
            how = (f"{workers} at a time, ~{workers * MT_FIXTURE_THREADS}/{os.cpu_count()} threads "
                   "per CPU; 0.11% on macOS arm64, no measured power on Windows x64")
        else:
            how = "sequential -- no power for this bug"
        for label, flags in (("jit=off", ["--jit=off"]), ("jit=1", ["--jit=1"])):
            cmd = pin + [obr, "--nursery=256k"] + flags + [dest]
            bad = []

            def one(i, cmd=cmd):
                rc, out, err = run(cmd, env=env, cwd=bin_dir, timeout=300)
                if rc != 0 or b"PASS" not in out or b"FAIL" in out:
                    return f"run {i}: {detail(rc, out, err)}"
                return None

            if workers > 1:
                with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
                    bad = [r for r in pool.map(one, range(MT_NURSERY_LOOP_RUNS)) if r]
            else:
                bad = [r for r in (one(i) for i in range(MT_NURSERY_LOOP_RUNS)) if r]
            check(f"{name} passes {MT_NURSERY_LOOP_RUNS} runs with --nursery=256k ({label}, {how}; "
                  f"{len(bad)} failed)", not bad, "; ".join(bad[:3]))


# Run with small nurseries (check_nursery_and_gc_stats); each prints PASS.
NURSERY_STRESS_TESTS = ("obj_size_layout", "minor_gc_stress", "core_thread_gc_stress", "gc_minor_closure_capture",
                        "gc_zero_field_nursery_end", "gc_closure_capture_nursery_end",
                        # instance IDs stay put when their objects move, and Hash and Map
                        # keyed by BasicCompare objects keep their entries
                        "gc_instance_id_stable",
                        # an -opt s3 inlined callee's object local stays a root; the
                        # old layout lost it interpreted, which the runner never runs
                        "opt_inline_and_or_slots",
                        # #913: the collector's closure-declaration lookup inserted into
                        # a std::map from several marking threads. Each absent id is a
                        # race window exactly once, so this one puts a fresh id per
                        # worker per round into live frames -- and it needs a small
                        # nursery, because the path is in the young-gen scan and the
                        # default nursery gave it no minor collections at all
                        "gc_closure_ids_stress",
                        # a conditional's object value pending across a
                        # collection point lives in the and/or slot, which interpreted
                        # and ARM64 JIT frames did not scan (#1429-#1431)
                        "gc_cond_value_root",
                        # the same value in an INLINED helper's and/or temporary,
                        # which the inliner declared Int in the caller's frame: the
                        # word loaded from it was no root while it waited on the
                        # operand stack
                        "gc_inline_conditional_temp",
                        # an instance of a generic class keeps the word its type
                        # arguments are in when it is promoted, and a cast still
                        # holds it to them; on eight threads, with the type of each
                        # 'new' read from the instance its method runs on
                        "generic_instance_type_word", "generic_cast_check", "generic_cast_check_threads",
                        "generic_cast_check_parameters")
NURSERY_STRESS_SIZES = ("128k", "256k")

# Looped with a 256k nursery in both JIT modes (check_nursery_and_gc_stats).
# One pinned run takes about 0.2s, so 100 per mode costs ~40s for both. The
# pre-fix crash rate pinned to two CPUs measured 0.26% per run (15 in 5800), so
# these 200 runs catch a regression roughly 40% of the time -- worth having,
# nowhere near a guarantee; the long loops belong in the stress probe.
MT_NURSERY_LOOP_TEST = "gc_mt_small_nursery_stress"
MT_NURSERY_LOOP_RUNS = 100
# Worker threads the fixture spawns per run, and how far past the CPU count the
# unpinned path aims to push them. 3x matches what pinning achieves on Linux
# (8 fixture threads against 2 CPUs); it is a target for the same starvation,
# not a second measured configuration.
MT_FIXTURE_THREADS = 8
MT_OVERSUBSCRIBE = 3

# The verifier's report prefix. Not a bare b"gc-verify": its back-off notice
# "[gc-verify] verification took N% of wall time" is printed by clean runs that
# are slow enough, and matching it failed them.
VERIFY_REPORT = b">>> gc-verify:"


# Existing GC stress and collection tests that must pass unchanged, and print
# the same stdout, with the verifier checking every collection.
VERIFY_CLEAN_TESTS = ("minor_gc_stress", "core_thread_gc_stress", "jit_gc_stress", "jit_closure_gc_fixup",
                      "collect_map_ops", "collect_vector_ops", "collect_hash_ops", "collect_set_ops",
                      # G12: a closure capture reached only through an old holder
                      "closure_capture_old_holder_g12",
                      # Bool[] declared as a byte array in every declaration kind,
                      # and array captures including Bool[] (B2 wrong memory TYPE)
                      "gc_bool_array_declaration", "closure_array_param_capture",
                      # an and/or callee inlined into a caller without one: its locals
                      # must sit in the slots declared for them (B2, Fill:i, slot 7)
                      "gc_scoped_local_slot_types", "gc_zero_field_nursery_end",
                      "opt_inline_and_or_slots",
                      # an inlined and/or temporary declared as the object or array
                      # it holds: a wrong declaration is a B2 wrong memory TYPE
                      "gc_inline_conditional_temp")

# Each injected fault and the report the verifier must stop the program with.
VERIFY_INJECTIONS = (("field", b">>> gc-verify: B2 violation"),
                     ("barrier", b">>> gc-verify: A2 violation"),
                     # the marked word still points into the nursery range: B3
                     ("mark", b">>> gc-verify: B3 violation"),
                     # a character stored in a Char[]'s spare element: B5
                     ("terminator", b">>> gc-verify: B5 violation"))


def extra_libs(src):
    libs = "cipher,collect,xml,json"
    with open(src, encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("# EXTRA_LIBS:"):
                libs += "," + line.split(":", 1)[1].strip()
    return libs


def verify_section(obc, obr, env, bin_dir):
    """OBJECK_GC_VERIFY checks every collection against the collector's
    invariants (core/vm/arch/memory_verify.cpp) and aborts with a report.

    (a) with it on, the GC stress tests and four collection tests still pass
        and print what they print without it, interpreted and with --jit=1;
    (b) each OBJECK_GC_VERIFY_INJECT fault makes obr exit non-zero with the
        verifier's report -- the proof the verifier can fail -- while the same
        fixture passes with the verifier on and no fault;
    (c) with the verifier off, an injection request is ignored and the output
        is unchanged, and a malformed value is refused.
    """
    plain = {k: v for k, v in env.items() if not k.startswith("OBJECK_GC_VERIFY")}
    verify = dict(plain)
    verify["OBJECK_GC_VERIFY"] = "1"

    def compile_test(name):
        src = os.path.join(SCRIPT_DIR, name + ".obs")
        obe = os.path.join(SCRIPT_DIR, name + ".obe")
        rc, out, err = run([obc, "-src", src, "-lib", extra_libs(src), "-opt", "s3", "-dest", obe],
                           env=plain, cwd=bin_dir)
        check(f"{name} compiles", rc == 0 and os.path.exists(obe), (out + err).decode(errors="replace")[-300:])
        return obe if rc == 0 else None

    for name in VERIFY_CLEAN_TESTS:
        obe = compile_test(name)
        if not obe:
            continue
        for label, flags in (("jit=off", ["--jit=off"]), ("jit=1", ["--jit=1"])):
            rc0, out0, err0 = run([obr] + flags + [obe], env=plain, cwd=bin_dir)
            rc, out, err = run([obr] + flags + [obe], env=verify, cwd=bin_dir)
            detail = f"rc={rc} out={out[-120:]!r} stderr={err.decode(errors='replace')[-400:]!r}"
            check(f"{name} passes under OBJECK_GC_VERIFY=1 ({label})",
                  rc0 == 0 and rc == 0 and VERIFY_REPORT not in err, detail)
            check(f"{name} prints the same with the verifier on ({label})", out == out0,
                  f"off={out0[-160:]!r} on={out[-160:]!r}")

    obe = compile_test("vm_gc_verify_inject")
    if not obe:
        return
    for label, flags in (("jit=off", ["--jit=off"]), ("jit=1", ["--jit=1"])):
        rc0, out0, err0 = run([obr] + flags + [obe], env=plain, cwd=bin_dir)
        check(f"injection fixture passes without the verifier ({label})",
              rc0 == 0 and b"PASS:" in out0, f"rc={rc0} out={out0[-120:]!r}")
        rc, out, err = run([obr] + flags + [obe], env=verify, cwd=bin_dir)
        check(f"injection fixture passes with the verifier and no fault ({label})",
              rc == 0 and out == out0 and VERIFY_REPORT not in err,
              f"rc={rc} out={out[-120:]!r} stderr={err.decode(errors='replace')[-300:]!r}")
        for mode, report in VERIFY_INJECTIONS:
            injected = dict(verify)
            injected["OBJECK_GC_VERIFY_INJECT"] = mode
            rc, out, err = run([obr] + flags + [obe], env=injected, cwd=bin_dir)
            check(f"OBJECK_GC_VERIFY_INJECT={mode} is caught: non-zero exit and the verifier's report ({label})",
                  rc != 0 and report in err and b"PASS:" not in out,
                  f"rc={rc} out={out[-120:]!r} stderr={err.decode(errors='replace')[-400:]!r}")
            ignored = dict(plain)
            ignored["OBJECK_GC_VERIFY_INJECT"] = mode
            rc, out, err = run([obr] + flags + [obe], env=ignored, cwd=bin_dir)
            check(f"OBJECK_GC_VERIFY_INJECT={mode} without the verifier changes nothing ({label})",
                  rc == 0 and out == out0 and VERIFY_REPORT not in err,
                  f"rc={rc} out={out[-120:]!r} stderr={err.decode(errors='replace')[-300:]!r}")

    bad = dict(plain)
    bad["OBJECK_GC_VERIFY"] = "sometimes"
    rc, out, err = run([obr, obe], env=bad, cwd=bin_dir)
    check("OBJECK_GC_VERIFY=sometimes is refused with a message naming what was expected",
          rc != 0 and b"expected a positive collection period or 'checkmark'" in err,
          f"rc={rc} stderr={err.decode(errors='replace')[-200:]!r}")


def compile_fixture(obc, name, env, bin_dir):
    # compile programs/regression/<name>.obs next to itself; the .obe path, or None
    src = os.path.join(SCRIPT_DIR, name + ".obs")
    dest = os.path.join(SCRIPT_DIR, name + ".obe")
    rc, out, err = run([obc, "-src", src, "-dest", dest], env=env, cwd=bin_dir)
    check(f"{name} compiles", rc == 0 and os.path.exists(dest), err.decode(errors="replace")[-300:])
    return dest if rc == 0 and os.path.exists(dest) else None


def check_signal_dispatch(obc, obr, env, bin_dir):
    # ---- Runtime->SetSignal handlers run on a VM thread -----------------------------
    # signal_dispatch.obs allocates hard while this script sends SIGINT and SIGTERM as
    # fast as it can. A handler that runs an Objeck method inside the OS signal
    # handler (allocating, taking the collector's locks) deadlocks or corrupts the
    # thread it interrupted; the VM only records the signal there and a dispatcher
    # thread runs the method. A hang is the failure, so the run is bounded.
    if os.name == "nt":
        return
    import signal as os_signal
    import tempfile
    import time
    dest = compile_fixture(obc, "signal_dispatch", env, bin_dir)
    if not dest:
        return
    rc, out, err = run([obr, dest, "raise"], env=env, cwd=SCRIPT_DIR)
    check("a handler has run by the time Runtime->RaiseSignal returns",
          rc == 0 and b"raised terminations=1" in out and b"raised interrupts=1" in out,
          f"rc={rc} out={out[-200:]!r} err={err[-200:]!r}")
    for jit in ("--jit=off", "--jit=1"):
        with tempfile.TemporaryDirectory() as scratch:
            ready = os.path.join(scratch, "ready")
            proc = subprocess.Popen([obr, jit, "--nursery=256k", dest, "storm", ready], env=env, cwd=SCRIPT_DIR,
                                    stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            deadline = time.time() + 60
            while not os.path.exists(ready) and proc.poll() is None and time.time() < deadline:
                time.sleep(0.01)
            sent = 0
            while proc.poll() is None and time.time() < deadline:
                try:
                    proc.send_signal(os_signal.SIGINT if sent % 2 == 0 else os_signal.SIGTERM)
                except ProcessLookupError:
                    break
                sent += 1
                time.sleep(0.0005)
            hung = proc.poll() is None
            if hung:
                proc.kill()
            out, err = proc.communicate()
            seen = re.search(rb"seen=(\d+)", out)
            check(f"signal storm {jit}: the program finishes and exits 0 ({sent} signals sent)",
                  not hung and proc.returncode == 0 and b"PASS: signal_dispatch storm" in out,
                  f"hung={hung} rc={proc.returncode} out={out[-200:]!r} err={err[-300:]!r}")
            check(f"signal storm {jit}: handlers ran",
                  seen is not None and int(seen.group(1)) > 0, f"out={out[-200:]!r}")

    # ---- the dispatcher is started once --------------------------------------------
    # Eight threads register their first SIGINT and SIGTERM handlers at the same moment.
    # Two that both found the dispatcher missing each made a wake-up pipe and a thread;
    # the first pipe and its thread were left behind. The process must end up with one
    # pipe (two descriptors) and one thread beyond main, every time. Linux only: the
    # count is read from /proc. Standard streams are files here, so no pipe is theirs.
    #
    # The thread count is taken once the task list has settled. Thread->Join returns
    # when the kernel wakes the joiner, which is before the joined thread's task leaves
    # /proc/<pid>/task: about one attempt in a hundred the list still held a registrar
    # that had already been joined (measured: state R or already gone when looked at,
    # and out of the list within 2 ms; never a second task in the pipe read). A
    # dispatcher never exits, so a second one is still there however long the wait, and
    # the count stays as strict about it. OBJECK_SIGNAL_RACE_ATTEMPTS sets the number of
    # attempts (40), for a soak.
    if sys.platform.startswith("linux"):
        worst_pipes, worst_threads, failed_runs = 0, 0, ""
        for attempt in range(int(os.environ.get("OBJECK_SIGNAL_RACE_ATTEMPTS", "40"))):
            with tempfile.TemporaryDirectory() as scratch:
                ready = os.path.join(scratch, "ready")
                with open(os.path.join(scratch, "out"), "wb") as out_file:
                    proc = subprocess.Popen([obr, dest, "race", ready], env=env, cwd=SCRIPT_DIR,
                                            stdin=subprocess.DEVNULL, stdout=out_file, stderr=subprocess.STDOUT)
                    deadline = time.time() + 60
                    while not os.path.exists(ready) and proc.poll() is None and time.time() < deadline:
                        time.sleep(0.005)
                    pipes, threads = -1, -1
                    if os.path.exists(ready) and proc.poll() is None:
                        fd_dir = f"/proc/{proc.pid}/fd"
                        pipes = 0
                        for fd in os.listdir(fd_dir):
                            try:
                                if os.readlink(os.path.join(fd_dir, fd)).startswith("pipe:"):
                                    pipes += 1
                            except OSError:
                                pass
                        threads = len(os.listdir(f"/proc/{proc.pid}/task"))
                        settle = time.time() + 2.0
                        while threads > 2 and time.time() < settle:
                            time.sleep(0.005)
                            threads = len(os.listdir(f"/proc/{proc.pid}/task"))
                        os.remove(ready)
                    try:
                        proc.wait(timeout=60)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()
                with open(os.path.join(scratch, "out"), "rb") as out_file:
                    text = out_file.read()
                if proc.returncode != 0 or b"PASS: signal_dispatch race" not in text or pipes < 0:
                    failed_runs = f"run {attempt}: rc={proc.returncode} pipes={pipes} out={text[-200:]!r}"
                    break
                worst_pipes = max(worst_pipes, pipes)
                worst_threads = max(worst_threads, threads)
        check("signal handlers registered by eight threads at once: every run finishes", not failed_runs, failed_runs)
        check(f"signal handlers registered by eight threads at once: one wake-up pipe (most descriptors seen: {worst_pipes})",
              not failed_runs and worst_pipes == 2)
        check(f"signal handlers registered by eight threads at once: one dispatcher thread (most threads left once settled: {worst_threads})",
              not failed_runs and worst_threads == 2)

    # ---- no dispatcher, no handler ---------------------------------------------------
    # OBJECK_SIGNAL_TEST_FAULT makes the wake-up, or the dispatcher thread, fail to
    # start. SetSignal for SIGINT/SIGTERM then fails and says so; it used to go on and
    # install a handler that ran the Objeck method inside the OS signal handler.
    # "alloc" is the thread's start running out of memory (std::bad_alloc, where "thread"
    # is std::system_error): only std::system_error was handled, so that failure left the
    # dispatcher's start as an exception, with the wake-up pipe (or event) still open,
    # and ended the program as "out of memory" instead of failing the one call.
    for stage in ("wake", "thread", "alloc"):
        fault_env = dict(env)
        fault_env["OBJECK_SIGNAL_TEST_FAULT"] = stage
        rc, out, err = run([obr, dest], env=fault_env, cwd=SCRIPT_DIR)
        check(f"signal dispatcher cannot start ({stage}): SetSignal fails and says why",
              rc != 0 and b"Unable to start the signal dispatcher" in err and b"PASS: signal_dispatch" not in out,
              f"rc={rc} out={out[-200:]!r} err={err[-300:]!r}")


def check_file_fifo_gc_park(obc, obr, env, bin_dir):
    # ---- a FIFO read through the file API parks -------------------------------------
    # file_fifo_gc_park.obs opens a FIFO with FileReader and reads it with
    # ReadBuffer(Char[]) on one thread while main allocates through many collections.
    # The open (which looks one byte ahead) and the read waited as a running mutator, so
    # the first collection waited for them and main never finished allocating. This
    # script holds the FIFO's write end. In "read" mode it writes one byte at the start,
    # so the open returns and the thread waits in the read; in "open" mode it writes
    # nothing, so the thread waited in the open (a FIFO is no longer looked ahead at:
    # check_fifo_line_ack; it now waits in the read). The rest is written only once the
    # program reports that it has allocated its fill: a program that never reports is
    # the failure (it is then released, so it can end). With OBJECK_GC_VERIFY the heap
    # is checked at every collection, the reader's re-rooted array included.
    #
    # "bytes", "byte" and "line" are the reader's other reads, which waited the same way:
    # ReadBuffer(Byte[]) in fread, ReadByte in fgetc, ReadLine in its fgetc loop. As
    # "read": one byte first, the rest (with a newline, which ends the line read) once
    # the program has allocated its fill. The write end is closed as soon as the rest is
    # written, so the byte ReadLine looks at after its line is the end of the file.
    if os.name == "nt" or not hasattr(os, "mkfifo"):
        return
    import tempfile
    import time
    dest = compile_fixture(obc, "file_fifo_gc_park", env, bin_dir)
    if not dest:
        return
    verify_env = dict(env)
    verify_env["OBJECK_GC_VERIFY"] = "1"
    runs = [("read", "--jit=off", "--jit=off", env), ("read", "--jit=1", "--jit=1", env),
            ("read", "--jit=1, OBJECK_GC_VERIFY", "--jit=1", verify_env),
            ("open", "--jit=off", "--jit=off", env), ("open", "--jit=1", "--jit=1", env)]
    for other in ("bytes", "byte", "line"):
        runs += [(other, "--jit=off", "--jit=off", env), (other, "--jit=1", "--jit=1", env),
                 (other, "--jit=1, OBJECK_GC_VERIFY", "--jit=1", verify_env)]
    for mode, label, jit, run_env in runs:
        with tempfile.TemporaryDirectory() as scratch:
            fifo = os.path.join(scratch, "fifo")
            collected = os.path.join(scratch, "collected")
            os.mkfifo(fifo)
            # read-write, so this open does not wait for the program's reader (Linux and macOS allow it)
            write_end = os.open(fifo, os.O_RDWR)
            if mode != "open":
                os.write(write_end, b"h")
            proc = subprocess.Popen([obr, jit, "--nursery=256k", dest, fifo, collected, mode], env=run_env, cwd=SCRIPT_DIR,
                                    stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            deadline = time.time() + 30
            while not os.path.exists(collected) and proc.poll() is None and time.time() < deadline:
                time.sleep(0.01)
            ran_on = os.path.exists(collected)
            os.write(write_end, {"read": b"ello", "open": b"hello"}.get(mode, b"ello\n"))
            if mode in ("bytes", "byte", "line"):
                os.close(write_end)
            try:
                out, err = proc.communicate(timeout=60)
            except subprocess.TimeoutExpired:
                proc.kill()
                out, err = proc.communicate()
            if mode in ("read", "open"):
                os.close(write_end)
            check(f"FIFO {mode} through the file API {label}: collections run while it waits", ran_on,
                  f"rc={proc.returncode} out={out[-200:]!r} err={err[-300:]!r}")
            check(f"FIFO {mode} through the file API {label}: the read returns its text after them",
                  proc.returncode == 0 and b"PASS: file_fifo_gc_park read" in out,
                  f"rc={proc.returncode} out={out[-200:]!r} err={err[-300:]!r}")


def check_fifo_line_ack(obc, obr, env, bin_dir):
    # ---- a line read from a FIFO returns when the line is complete --------------------
    # fifo_line_ack.obs reads lines from one FIFO and answers on another. This script is
    # the writer: it sends "ready", keeps the FIFO open and waits for the program's "ack"
    # before it sends "done". A FileReader looked one byte ahead after each line (and
    # after opening), which on a FIFO is a wait for the writer's NEXT message: the program
    # had its line and could not return from ReadLine to acknowledge it, so the writer
    # waited for an answer that the reader was waiting to be allowed to give. In "open"
    # mode nothing is written until the program has said "hello", which it can only do
    # if opening the FIFO did not wait for a first byte. Whatever happens the rest is
    # written in the end, so the program can finish and the failure is a failed check.
    if os.name == "nt" or not hasattr(os, "mkfifo"):
        return
    import time
    dest = compile_fixture(obc, "fifo_line_ack", env, bin_dir)
    if not dest:
        return
    for mode in ("line", "open"):
        for jit in ("--jit=off", "--jit=1"):
            with tempfile.TemporaryDirectory() as scratch:
                data, ack = os.path.join(scratch, "data"), os.path.join(scratch, "ack")
                os.mkfifo(data)
                os.mkfifo(ack)
                # read-write, so neither open waits for the program's (Linux and macOS allow it)
                data_end = os.open(data, os.O_RDWR)
                ack_end = os.open(ack, os.O_RDWR | os.O_NONBLOCK)
                heard = b""

                def answered(text, seconds):
                    nonlocal heard
                    deadline = time.time() + seconds
                    while text not in heard and time.time() < deadline:
                        try:
                            heard += os.read(ack_end, 64)
                        except BlockingIOError:
                            time.sleep(0.01)
                    return text in heard

                if mode == "line":
                    os.write(data_end, b"ready\n")
                proc = subprocess.Popen([obr, jit, dest, data, ack, mode], env=env, cwd=SCRIPT_DIR,
                                        stdout=subprocess.PIPE, stderr=subprocess.PIPE)
                greeted = True
                if mode == "open":
                    greeted = answered(b"hello\n", 10)
                    os.write(data_end, b"ready\n")
                acknowledged = answered(b"ack\n", 10)
                os.write(data_end, b"done\n")
                os.close(data_end)
                try:
                    out, err = proc.communicate(timeout=30)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    out, err = proc.communicate()
                os.close(ack_end)
                detail = f"rc={proc.returncode} heard={heard!r} out={out[-200:]!r} err={err[-300:]!r}"
                if mode == "open":
                    check(f"FIFO line protocol {jit}: opening a FIFO nothing has been written to does not wait for a byte",
                          greeted, detail)
                check(f"FIFO line protocol ({mode}) {jit}: the first line is acknowledged before the writer sends the next",
                      acknowledged, detail)
                check(f"FIFO line protocol ({mode}) {jit}: both lines and the end of the FIFO are read",
                      proc.returncode == 0 and b"PASS: fifo_line_ack protocol" in out, detail)


def make_loopback_tls_cert(scratch):
    """A self-signed certificate and key for 127.0.0.1 in 'scratch', made with the openssl
    command the TLS regression tests use; (cert, key), or None when openssl is not there.
    Valid from 2025, not from the second it is made: a clock that steps back (WSL2 does)
    otherwise makes a new certificate "not yet valid" now and then."""
    openssl = shutil.which("openssl")
    if not openssl:
        return None
    cnf = os.path.join(scratch, "openssl.cnf")
    forward = scratch.replace("\\", "/")
    with open(cnf, "w") as out:
        out.write("[req]\ndistinguished_name = dn\n[dn]\n[ca]\ndefault_ca = fixture\n"
                  f"[fixture]\ndatabase = {forward}/index.txt\nserial = {forward}/serial\nnew_certs_dir = {forward}\n"
                  "policy = any\ndefault_md = sha256\nunique_subject = no\n[any]\ncommonName = supplied\n"
                  "[server]\nbasicConstraints = critical,CA:TRUE\nsubjectKeyIdentifier = hash\n"
                  "subjectAltName = DNS:localhost,IP:127.0.0.1\n")
    open(os.path.join(scratch, "index.txt"), "w").close()
    with open(os.path.join(scratch, "serial"), "w") as out:
        out.write("01\n")
    cert, key, request = (os.path.join(scratch, n) for n in ("cert.pem", "key.pem", "request.csr"))
    rc, _, _ = run([openssl, "req", "-new", "-newkey", "rsa:2048", "-nodes", "-config", cnf, "-subj", "/CN=localhost",
                    "-keyout", key, "-out", request])
    if rc == 0:
        rc, _, _ = run([openssl, "ca", "-batch", "-selfsign", "-notext", "-config", cnf, "-extensions", "server",
                        "-keyfile", key, "-in", request, "-startdate", "250101000000Z", "-enddate", "491231235959Z",
                        "-out", cert])
    return (cert, key) if rc == 0 and os.path.exists(cert) else None


def check_tls_byte_read_eof(obc, obr, env, bin_dir):
    # ---- a TLS Byte[] read at the end of the stream returns 0 ------------------------
    # tls_byte_read_eof.obs connects to a TLS server run here, which sends "abc" and then
    # closes the TCP connection without a close_notify alert: the one way a TLS read ends
    # with "no more bytes" (status 0) rather than an alert. ReadBuffer(offset, num, Byte[])
    # read a byte at a time and counted every attempt, that one included, so the read at
    # the end of the stream returned 1 and stored a zero byte at 'offset'. It must return
    # 0 and leave the array as it was, as a plain TCP socket does.
    import socket
    import ssl
    import threading
    dest = compile_fixture(obc, "tls_byte_read_eof", env, bin_dir)
    if not dest:
        return
    for jit in ("--jit=off", "--jit=1"):
        with tempfile.TemporaryDirectory() as scratch:
            made = make_loopback_tls_cert(scratch)
            if not made:
                print("  [SKIP] TLS Byte[] read at the end of the stream: no openssl command to make a certificate")
                return
            cert, key = made
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(cert, key)
            listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            listener.bind(("127.0.0.1", 0))
            listener.listen(1)
            listener.settimeout(30)
            served = []

            def serve():
                try:
                    raw, _ = listener.accept()
                    raw.settimeout(30)
                    tls = context.wrap_socket(raw, server_side=True)
                    tls.sendall(b"abc")
                    # the TCP connection ends here, with no close_notify: the descriptor is
                    # closed as a plain socket (detach), not unwrap()
                    socket.socket(fileno=tls.detach()).close()
                    served.append("ok")
                except Exception as error:   # the client's result reports the failure
                    served.append(repr(error))

            thread = threading.Thread(target=serve, daemon=True)
            thread.start()
            rc, out, err = run([obr, jit, dest, str(listener.getsockname()[1]), cert], env=env, cwd=SCRIPT_DIR)
            thread.join(30)
            listener.close()
            check(f"TLS Byte[] read at the end of the stream {jit}: returns 0 and stores nothing",
                  rc == 0 and b"PASS: tls_byte_read_eof read" in out,
                  f"rc={rc} server={served} out={out[-300:]!r} err={err[-300:]!r}")


def check_tls_listen_close_race(obc, obr, env, bin_dir):
    # ---- Close() while another thread is inside Listen() -----------------------------
    # tls_listen_close_race.obs closes a TLS (and a DTLS) server 250 ms into a Listen()
    # that OBJECK_NATIVE_TEST_PAUSE holds for 600 ms at one of two points: just after the
    # server object has been given its native context, and just before. Listen() used to
    # store the context and then read the bound port through it (a DTLS server wrote to it
    # too); a Close() in between freed it. The program checks what a program can see: the
    # Listen() returns, a second Close() leaves the port free. The use of freed memory
    # itself is what an AddressSanitizer build of obr reports here before the change.
    dest = compile_fixture(obc, "tls_listen_close_race", env, bin_dir)
    if not dest:
        return
    with tempfile.TemporaryDirectory() as scratch:
        made = make_loopback_tls_cert(scratch)
        if not made:
            print("  [SKIP] Close() during Listen(): no openssl command to make a certificate")
            return
        cert, key = made
        for kind in ("tls", "dtls"):
            for point in ("published", "publishing"):
                paused = dict(env)
                paused["OBJECK_NATIVE_TEST_PAUSE"] = f"{kind}-listen-{point}=600"
                rc, out, err = run([obr, dest, kind, cert, key], env=paused, cwd=SCRIPT_DIR)
                check(f"{kind} server closed while Listen() is paused just {'after' if point == 'published' else 'before'} "
                      "it has its context: Listen() returns and the port is left free",
                      rc == 0 and b"PASS: tls_listen_close_race run" in out,
                      f"rc={rc} out={out[-300:]!r} err={err[-600:]!r}")


def check_dtls_accept_handoff(obc, obr, env, bin_dir):
    # ---- a DTLS accept takes its listening socket for the client safely ---------------
    # POSIX only (on Windows a DTLS server keeps one socket and hands none over).
    # dtls_accept_handoff.obs, with Accept() held at a point by OBJECK_NATIVE_TEST_PAUSE:
    #   reuse: held with the socket connected to a client and no new listener yet, while
    #          the server is closed and a TCP server is opened, which is given the closed
    #          listener's descriptor number. The accept used to go on with that number, fail
    #          because the server was closed, and close it: the unrelated TCP server.
    #   two:   held when a ClientHello has been seen. Two threads accepting on one server
    #          both saw the one hello and both took the same socket.
    if os.name == "nt":
        return
    dest = compile_fixture(obc, "dtls_accept_handoff", env, bin_dir)
    if not dest:
        return
    with tempfile.TemporaryDirectory() as scratch:
        made = make_loopback_tls_cert(scratch)
        if not made:
            print("  [SKIP] DTLS accept handoff: no openssl command to make a certificate")
            return
        cert, key = made
        for mode, pause, what in (("reuse", "dtls-accept-before-handoff=900",
                                   "a server closed under a paused accept does not cost another socket its descriptor"),
                                  ("two", "dtls-accept-hello-seen=400",
                                   "two accepts on one server: one takes the client, the other the next client")):
            paused = dict(env)
            paused["OBJECK_NATIVE_TEST_PAUSE"] = pause
            rc, out, err = run([obr, dest, mode, cert, key], env=paused, cwd=SCRIPT_DIR)
            check(f"DTLS accept ({mode}): {what}",
                  rc == 0 and b"PASS: dtls_accept_handoff run" in out,
                  f"rc={rc} out={out[-400:]!r} err={err[-400:]!r}")


def check_udp_fallback_close(obc, obr, env, bin_dir):
    # ---- Close() of a UDP client that is moving to its next address -------------------
    # POSIX only (on Windows a client is always connected again; no socket replaces it).
    # udp_fallback_close.obs with three test hooks: the move is made to replace the socket
    # (OBJECK_NATIVE_TEST_FAULT=udp-advance-reconnect-refused), held for 800 ms with the fresh socket ready
    # (udp-advance-before-replace), and the reader held for 1500 ms before its receive
    # (udp-receive-entry). Close() comes 300 ms into the hold. The replacement used to be put in
    # place when the hold ended, over the socket Close() had shut down, and the reader then waited on
    # it for good. The client needs a name that is ::1 first and 127.0.0.1 after it:
    # "localhost" on macOS and many Linux hosts; on Ubuntu, whose hosts file gives localhost
    # 127.0.0.1 alone, a name under .localhost when systemd-resolved answers. With no such
    # name there is no move to hold: skipped, and said.
    if os.name == "nt":
        return
    import socket
    name = None
    for candidate in ("localhost", "localhost.localdomain", "udp-fallback.localhost"):
        try:
            found = [info[4][0] for info in socket.getaddrinfo(candidate, 9, type=socket.SOCK_DGRAM)]
        except OSError:
            continue
        if found and found[0] == "::1" and "127.0.0.1" in found:
            name = candidate
            break
    if not name:
        print("  [SKIP] UDP client closed during its move: no name here is ::1 and then 127.0.0.1")
        return
    dest = compile_fixture(obc, "udp_fallback_close", env, bin_dir)
    if not dest:
        return
    paused = dict(env)
    paused["OBJECK_NATIVE_TEST_FAULT"] = "udp-advance-reconnect-refused"
    paused["OBJECK_NATIVE_TEST_PAUSE"] = "udp-advance-before-replace=800,udp-receive-entry=1500"
    rc, out, err = run([obr, dest, name], env=paused, cwd=SCRIPT_DIR)
    check("a UDP client closed while its move to the next address is held: the read and the write return",
          rc == 0 and b"PASS: udp_fallback_close (move held)" in out,
          f"rc={rc} out={out[-400:]!r} err={err[-400:]!r}")


def check_tls_read_order(obc, obr, env, bin_dir):
    # ---- two threads reading one TLS socket get its bytes in order -------------------
    # tls_read_order.obs: the peer sends F0 41 42. One thread reads one character, which
    # takes F0 and then 41 while looking for the rest of the character; 41 is not part of
    # it and is given back to the session. OBJECK_NATIVE_TEST_PAUSE holds that read for
    # 600 ms between taking 41 and giving it back, and a second thread calls ReadByte()
    # in the middle. Reads of a session were not serialized, so the second thread got 42
    # and the read after it 41. It must get 41, then 42.
    dest = compile_fixture(obc, "tls_read_order", env, bin_dir)
    if not dest:
        return
    with tempfile.TemporaryDirectory() as scratch:
        made = make_loopback_tls_cert(scratch)
        if not made:
            print("  [SKIP] TLS read order: no openssl command to make a certificate")
            return
        cert, key = made
        paused = dict(env)
        paused["OBJECK_NATIVE_TEST_PAUSE"] = "tls-char-before-pushback=600"
        for jit in ("--jit=off", "--jit=1"):
            rc, out, err = run([obr, jit, dest, cert, key], env=paused, cwd=SCRIPT_DIR)
            check(f"TLS reads from two threads {jit}: the byte one read gives back is the next read's, before the byte after it",
                  rc == 0 and b"PASS: tls_read_order run" in out,
                  f"rc={rc} out={out[-300:]!r} err={err[-300:]!r}")


def check_tls_select_read(obc, obr, env, bin_dir):
    # ---- Select on a TLS socket while another thread reads it --------------------------
    # tls_select_read.obs. The readiness check read the session's read state (the bytes
    # mbedTLS holds, the byte a Char[] read gives back) with no lock while a read on
    # another thread wrote it; it now takes the session's read lock if it is free and
    # answers "not ready" when a read is in progress. Two parts:
    #   held:   a Char[] read is held (OBJECK_NATIVE_TEST_PAUSE) after it has taken the
    #           byte that follows an incomplete character and before it gives it back.
    #           Nothing is readable then, and Select must say so; once the read has
    #           returned, Select must report the byte it gave back, and the next read gets
    #           it.
    #   stream: one thread reads characters, another polls Select the whole time, and the
    #           peer sends groups cut in the middle of a three-byte character and followed
    #           by a lead byte nothing completes, so a byte is given back in every group.
    #           Every character must arrive, in order, and Select must be "not ready" when
    #           all has been read.
    # The unsynchronized read itself is what a ThreadSanitizer build of obr reports in
    # the stream part before the change.
    dest = compile_fixture(obc, "tls_select_read", env, bin_dir)
    if not dest:
        return
    with tempfile.TemporaryDirectory() as scratch:
        made = make_loopback_tls_cert(scratch)
        if not made:
            print("  [SKIP] TLS Select while reading: no openssl command to make a certificate")
            return
        cert, key = made
        paused = dict(env)
        paused["OBJECK_NATIVE_TEST_PAUSE"] = "tls-char-before-pushback=600"
        for jit in ("--jit=off", "--jit=1"):
            rc, out, err = run([obr, jit, dest, "held", cert, key], env=paused, cwd=SCRIPT_DIR)
            check(f"TLS Select {jit}: not ready while a read holds the byte it will give back, ready once it has",
                  rc == 0 and b"PASS: tls_select_read run" in out,
                  f"rc={rc} out={out[-300:]!r} err={err[-300:]!r}")
            rc, out, err = run([obr, jit, dest, "stream", cert, key], env=env, cwd=SCRIPT_DIR)
            check(f"TLS Select {jit}: polled throughout a read of characters split across writes, nothing is lost or out of order",
                  rc == 0 and b"PASS: tls_select_read run" in out,
                  f"rc={rc} out={out[-300:]!r} err={err[-300:]!r}")


def check_vm_exit_flush(obc, obr, env, bin_dir):
    # ---- every VM-initiated exit flushes what the program printed ------------------
    # vm_exit_flush.obs prints 3000 lines and a last piece with no newline, then ends
    # the process three ways. stdout is a pipe here, so the C library holds the bytes
    # until something flushes them. With a second thread alive the VM ends the process
    # with _Exit (#877), which flushes nothing itself.
    dest = compile_fixture(obc, "vm_exit_flush", env, bin_dir)
    if not dest:
        return
    expected = "".join(f"line {i} of output printed before the VM ends the process\n"
                       for i in range(3000)).encode() + b"tail-without-newline"
    hooks_env = dict(env)
    hooks_env["OBJECK_GC_TEST_HOOKS"] = "1"
    cases = (
        ("exit", "Runtime->Exit(3) with a second thread running", lambda rc: rc == 3, ""),
        ("error", "a Nil dereference with a second thread running", lambda rc: rc != 0 and rc != -999, ""),
        ("oom", "the collector's fatal out-of-memory exit", lambda rc: rc == 1,
         "garbage collector: out of memory"),
    )
    for jit in ("--jit=off", "--jit=1"):
        for mode, what, status_ok, message in cases:
            rc, out, err = run([obr, jit, dest, mode], env=hooks_env, cwd=SCRIPT_DIR, timeout=120)
            # Windows writes a newline as CR LF (3000 lines make 3000 extra bytes): compare the text
            out = out.replace(b"\r\n", b"\n")
            check(f"vm exit {jit}, {what}: every byte printed before it is delivered",
                  out.startswith(expected) and b"FAIL" not in out,
                  f"rc={rc} got {len(out)} of {len(expected)} bytes, ends {out[-60:]!r} err={err[-200:]!r}")
            check(f"vm exit {jit}, {what}: the exit status",
                  status_ok(rc), f"rc={rc} err={err[-200:]!r}")
            if message:
                check(f"vm exit {jit}, {what}: the VM's message is on stderr",
                      message.encode() in err, f"err={err[-200:]!r}")


def check_thread_fault_isolation(obc, obr, env, bin_dir):
    # ---- an error nothing catches: the process, or just the thread ----------------
    # --thread-faults=exit (the default) ends the program from whichever thread
    # raised the error. --thread-faults=isolate (or OBJECK_THREAD_FAULTS=isolate)
    # ends only a spawned thread: its bystanders finish, Join reports the fault and
    # the program exits 0. The main thread, Runtime->Exit and the flag's validation
    # never change. docs/research/thread_fault_isolation.md; the in-language checks
    # (every error kind, locks, 1000 repeats) are thread_fault_isolation.obs.
    dest = compile_fixture(obc, "vm_thread_fault_modes", env, bin_dir)
    if not dest:
        return

    def go(flags, mode, extra_env=None):
        e = dict(env)
        e.pop("OBJECK_THREAD_FAULTS", None)
        if extra_env:
            e.update(extra_env)
        rc, out, err = run([obr] + flags + [dest, mode], env=e, cwd=SCRIPT_DIR, timeout=120)
        return rc, out.decode(errors="replace"), err.decode(errors="replace")

    for jit in ("--jit=off", "--jit=1", None):
        label = jit or "default"
        jflags = [jit] if jit else []

        for mode, what in (("worker-fault", "a divide by zero"), ("worker-nil", "a Nil dereference in compiled code")):
            rc, out, err = go(jflags, mode)
            check(f"{label}: {what} in a worker ends the program by default",
                  rc != 0 and rc != -999 and "main continues" not in out and "UNREACHABLE" not in out,
                  f"rc={rc} out={out[-120:]!r}")

            for how, flags, extra in (("--thread-faults=isolate", ["--thread-faults=isolate"], None),
                                      ("OBJECK_THREAD_FAULTS=isolate", [], {"OBJECK_THREAD_FAULTS": "isolate"})):
                rc, out, err = go(jflags + flags, mode, extra)
                detail = f"rc={rc} out={out[-200:]!r} err={err[-200:]!r}"
                check(f"{label}: {what} in a worker under {how} ends only the worker",
                      rc == 0 and "steady finished: true" in out and "main continues" in out
                      and "UNREACHABLE" not in out, detail)
                check(f"{label}: and is reported on stderr and by Join under {how}",
                      ">>> " in err and "Unwinding local stack" in err
                      and ("fault reported: " + ("Divide by zero" if mode == "worker-fault" else "Attempting")) in out,
                      detail)

            rc, out, err = go(jflags + ["--thread-faults=exit"], mode, {"OBJECK_THREAD_FAULTS": "isolate"})
            check(f"{label}: --thread-faults=exit beats OBJECK_THREAD_FAULTS=isolate",
                  rc != 0 and "main continues" not in out, f"rc={rc} out={out[-120:]!r}")

        rc, out, err = go(jflags + ["--thread-faults=isolate"], "main-fault")
        check(f"{label}: a main-thread error still ends the program under isolation",
              rc != 0 and rc != -999 and "UNREACHABLE" not in out and "Divide by zero" in err, f"rc={rc} out={out[-120:]!r}")

        rc, out, err = go(jflags + ["--thread-faults=isolate"], "worker-exit")
        check(f"{label}: Runtime->Exit in a worker still ends the program under isolation, with its status",
              rc == 7 and "main continues" not in out, f"rc={rc} out={out[-120:]!r}")

    rc, out, err = go(["--thread-faults=bogus"], "worker-fault")
    check("--thread-faults=bogus is refused, naming the values",
          rc != 0 and "--thread-faults: expected 'exit' or 'isolate'" in (out + err), f"rc={rc} out={out[-120:]!r} err={err[-200:]!r}")


def check_stw_watchdog(obc, obr, env, bin_dir):
    # ---- the stop-the-world watchdog (OBJECK_STW_WATCHDOG_MS) -----------------------
    # stw_watchdog.obs stalls a worker in a call that never parks (a hook that needs
    # OBJECK_GC_TEST_HOOKS=1) while main forces a collection, so the collector waits
    # about 1.5 s. A watchdog set to 150 ms must say so on stderr, once, naming the
    # worker's method, and the program must still finish. Without the variable the same
    # run prints nothing extra: the wait is the one it always was.
    dest = compile_fixture(obc, "stw_watchdog", env, bin_dir)
    if not dest:
        return
    hooks_env = dict(env)
    hooks_env["OBJECK_GC_TEST_HOOKS"] = "1"
    hooks_env.pop("OBJECK_STW_WATCHDOG_MS", None)
    watch_env = dict(hooks_env)
    watch_env["OBJECK_STW_WATCHDOG_MS"] = "150"
    for jit in ("--jit=off", "--jit=1"):
        rc, out, err = run([obr, jit, "--nursery=256k", dest], env=watch_env, cwd=SCRIPT_DIR, timeout=120)
        text = err.decode(errors="replace")
        check(f"stw watchdog {jit}: the program still finishes", rc == 0 and b"PASS: stw_watchdog" in out,
              f"rc={rc} out={out[-200:]!r} err={text[-300:]!r}")
        check(f"stw watchdog {jit}: the stalled wait is reported", "[stw-watchdog] a collection has waited" in text,
              f"stderr={text[-400:]!r}")
        check(f"stw watchdog {jit}: the report names the thread that has not parked and its method",
              text.count("has not parked") == 1 and "StallWorker" in text, f"stderr={text[-400:]!r}")
        check(f"stw watchdog {jit}: the report is made once and the wait goes on",
              text.count("[stw-watchdog] a collection has waited") == 1 and "Still waiting" in text,
              f"stderr={text[-400:]!r}")
    rc, out, err = run([obr, "--jit=off", "--nursery=256k", dest], env=hooks_env, cwd=SCRIPT_DIR, timeout=120)
    check("stw watchdog off by default: same program, same output, nothing on stderr",
          rc == 0 and b"PASS: stw_watchdog" in out and b"[stw-watchdog]" not in err,
          f"rc={rc} out={out[-200:]!r} err={err[-300:]!r}")
    quiet_env = dict(env)
    quiet_env.pop("OBJECK_GC_TEST_HOOKS", None)
    quiet_env["OBJECK_STW_WATCHDOG_MS"] = "150"
    rc, out, err = run([obr, "--jit=off", "--nursery=256k", dest], env=quiet_env, cwd=SCRIPT_DIR, timeout=120)
    check("stw watchdog on, no stall: nothing is reported",
          rc == 0 and b"PASS: stw_watchdog" in out and b"[stw-watchdog]" not in err,
          f"rc={rc} out={out[-200:]!r} err={err[-300:]!r}")


def finish():
    print("")
    print("========================================")
    print(f"  Results: {passed} passed, {failed} failed")
    print(f"  Uncovered: {uncovered}")
    print("========================================")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

# Structured concurrency

**In plain words:** A thread is a part of a program that runs at the same time as other parts. This helps you start several and collect their results. New to Objeck? [Start here](../GETTING_STARTED.md).

Run work on several threads, wait for all of it, collect the results, and limit or coordinate the threads
while they run. `Thread` and `ThreadMutex` are built into the language and need no library.

| | |
|---|---|
| `use` | `System.Concurrency` |
| Compile with | `-lib concurrent` |
| Needs | nothing |

## Example

Two sums run at the same time and the program prints both once they have finished. Source: [`concurrency.obs`](../../programs/examples/libraries/concurrency.obs).

```ruby
use System.Concurrency;

class ConcurrencyExample {
  function : Main(args : String[]) ~ Nil {
    # the scope keeps track of the threads started in it
    scope := TaskScope->New();
    # each Spawn starts a function on its own thread and returns at once
    small := scope->Spawn(FuncRef->New(\() ~ System.Base : () => { return Work->SumTo(100); })<System.Base>);
    large := scope->Spawn(FuncRef->New(\() ~ System.Base : () => { return Work->SumTo(1000); })<System.Base>);
    # wait for both before reading what they returned
    scope->JoinAll();

    # a result comes back as an object, so cast it to what the task made
    "1..100  = {$(small->GetResult()->As(IntRef)->Get())}"->PrintLine();
    "1..1000 = {$(large->GetResult()->As(IntRef)->Get())}"->PrintLine();
    "tasks spawned: {$(scope->Size())}"->PrintLine();

    # only the main thread is left
    "threads still active: {$(Monitor->ActiveThreads())}"->PrintLine();
  }
}

class Work {
  # a task returns an object, so the sum is wrapped in an IntRef
  function : SumTo(n : Int) ~ System.Base {
    sum := 0;
    for(i := 1; i <= n; i += 1;) {
      sum += i;
    };
    return IntRef->New(sum);
  }
}
```

```text
$ obc -src concurrency.obs -lib concurrent
$ obr concurrency.obe
1..100  = 5050
1..1000 = 500500
tasks spawned: 2
threads still active: 1
```

Only one thread is still active at the end: the main one.

How it works:

1. `TaskScope->New()` creates a group of tasks.
2. `Spawn` starts a function on its own thread and returns a `Task` at once.
3. `JoinAll()` waits for every task; then `GetResult()` hands back what each function returned.
4. A task body is a `FuncRef<System.Base>`: it returns an object, and it can call functions but not
   instance methods.

## Limit how many run at once

A `Semaphore` with two permits lets two tasks through at a time:

```ruby
use System.Concurrency;

class Limit {
  @permits : static : Semaphore;
  @lock : static : ThreadMutex;
  @active : static : Int;
  @peak : static : Int;

  function : Main(args : String[]) ~ Nil {
    # at most two of the six tasks may be inside at once
    @permits := Semaphore->New(2);
    @lock := ThreadMutex->New("limit");

    # six tasks, each calling Work
    scope := TaskScope->New();
    for(i := 0; i < 6; i += 1;) {
      scope->Spawn(FuncRef->New(\() ~ System.Base : () => { return Limit->Work(); })<System.Base>);
    };
    scope->JoinAll();

    "never more than two at once: {$(@peak <= 2)}"->PrintLine();
    "permits free again: {$(@permits->Available())}"->PrintLine();
  }

  function : Work() ~ System.Base {
    # wait for a permit, and give it back when done
    @permits->Acquire();
    critical(@lock) {
      @active += 1;
      if(@active > @peak) {
        @peak := @active;
      };
    };
    Thread->Sleep(20);
    critical(@lock) {
      @active -= 1;
    };
    @permits->Release();
    return Nil;
  }
}
```

```text
$ obc -src limit.obs -lib concurrent
$ obr limit.obe
never more than two at once: true
permits free again: 2
```

`critical` guards the counters that several threads change. To join on every path out of a block, early
returns included, write `leaving { scope->JoinAll(); };` right after creating the scope.

## Wait until workers are ready

A `CountDownLatch` opens after a set number of signals:

```ruby
use System.Concurrency;

class Ready {
  @ready : static : CountDownLatch;

  function : Main(args : String[]) ~ Nil {
    # opens after three CountDown calls
    @ready := CountDownLatch->New(3);

    # start the three workers
    scope := TaskScope->New();
    for(i := 0; i < 3; i += 1;) {
      scope->Spawn(FuncRef->New(\() ~ System.Base : () => { return Ready->Prepare(); })<System.Base>);
    };

    # sleeps until every task has reported in
    @ready->Await();
    "all three are ready, still to go: {$(@ready->GetCount())}"->PrintLine();
    scope->JoinAll();
  }

  # each worker signals once when it is ready
  function : Prepare() ~ System.Base {
    @ready->CountDown();
    return Nil;
  }
}
```

```text
$ obc -src ready.obs -lib concurrent
$ obr ready.obe
all three are ready, still to go: 0
```

A `Barrier` is the two-way version: each thread waits for the others before any continues. `Cancel()` on a
scope only stops tasks that have not started running.

## Main classes

| Class | What you do with it |
|---|---|
| `TaskScope` | start and join work: `Spawn`, `JoinAll`, `Cancel`, `IsCancelled`, `Size` |
| `Task` | collect a result: `GetResult`, `IsDone`, `DidRun` |
| `Semaphore` | limit concurrent use: `Acquire`, `TryAcquire`, `Release`, `Available` |
| `CountDownLatch` | wait for a number of events: `CountDown`, `Await`, `GetCount` |
| `Barrier` | make a group meet: `Await`, `Leave`, `GetParties` |
| `Monitor` | watch the running program: `ActiveThreads`, `CpuCount`, `UsedMemory`, `LastPauseMicros` and other counters |

## More

- [`threads_12.obs`](../../programs/deploy/threads_12.obs): threads, critical sections and a `CountDownLatch`
- [API reference: `TaskScope`](https://www.objeck.org/api/latest/system.concurrency-taskscope.html)
- Source: [`concurrent.obs`](../../core/compiler/lib_src/concurrent.obs)

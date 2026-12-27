# Actors

**In plain words:** Several small workers in one program. They do not share variables; they send each other messages. New to Objeck? [Start here](../GETTING_STARTED.md).

Build a program from independent workers that pass messages instead of sharing memory, and that are restarted when they fail. Each actor handles one message at a time, so its state needs no locks. Supervisors make a multi-agent program survive a failing agent.

| | |
|---|---|
| `use` | `System.Actor` |
| Compile with | `-lib gen_collect,concurrent,actor` |
| Needs | nothing |

## Example

A worker counts jobs; a bad job makes it fail and its supervisor starts a fresh one. The program is [`actor.obs`](../../programs/examples/libraries/actor.obs):

```ruby
use System.Actor;

# what an actor does: Handle() is called once per message, one at a time, so
# @jobs needs no lock
class Worker implements ActorBehavior {
  @jobs : Int;

  New() {
  }

  method : public : Handle(me : Actor, mail : Mail) ~ Bool {
    # a CALL is a question that waits for an answer
    if(mail->GetKind() = Mail->Kind->CALL) {
      mail->Answer(IntRef->New(@jobs));
    }
    # DATA is a one-way message: here, a job to do
    else if(mail->GetKind() = Mail->Kind->DATA) {
      job := mail->GetPayload()->As(String);
      if(job->StartsWith("bad")) {
        # the actor fails; its supervisor decides what happens next
        Runtime->Raise(Error->New("cannot do {$job}"));
      };
      @jobs += 1;
    };
    return true;
  }
}

# the supervisor uses this to make a fresh worker after a failure
class WorkerFactory implements BehaviorFactory {
  New() {
  }

  method : public : Create() ~ ActorBehavior {
    return Worker->New();
  }
}

class Team {
  function : Main(args : String[]) ~ Nil {
    # restart a failed child, but give up after 3 failures in 60 seconds
    team := Supervisor->New("team", SupervisorStrategy->Kind->ONE_FOR_ONE, 3, 60);
    # PERMANENT: always restart it; 1000 ms to stop when asked
    team->AddChild(ChildSpec->New("worker", WorkerFactory->New(), ChildSpec->Restart->PERMANENT, 1000));
    team->Start();

    # send two jobs, then ask how many were done
    worker := team->GetChild("worker");
    worker->Send("job one");
    worker->Send("job two");
    "jobs done: {$(Jobs(worker))}"->PrintLine();

    # watch the worker, make it fail, and wait for the notice
    watcher := Mailbox->New();
    worker->Monitor(watcher);
    worker->Send("bad job");
    watcher->Receive(5000);
    "restarts: {$(team->GetRestartCount())}"->PrintLine();

    # ask the supervisor again: this is the new worker, with fresh state
    worker := team->GetChild("worker");
    "jobs done: {$(Jobs(worker))}"->PrintLine();

    # stop every child and wait for them
    team->Stop();
    team->Join(5000);
  }

  # ask a question and wait up to 5 seconds for the answer
  function : Jobs(worker : Actor) ~ Int {
    return worker->Call(Nil, 5000)->GetValue()->As(IntRef)->Get();
  }
}
```

```text
$ obc -src actor.obs -lib gen_collect,concurrent,actor
$ obr actor.obe
jobs done: 2
restarts: 1
jobs done: 0
```

The count goes back to 0 after the restart: state does not survive a failure, which is the point. The program kept running.

How it works:

- An `ActorBehavior` handles one `Mail` at a time.
- `Send` posts a message and moves on; `Call` waits, with a timeout, for an answer.
- The `Supervisor` restarts failed children, and gives up if they fail too often.

Recovery covers errors your code raises, not crashes of the virtual machine.

## Limit how much can queue up

```ruby
use System.Actor;

class Limited {
  function : Main(args : String[]) ~ Nil {
    # room for two messages; REJECT refuses more, BLOCK would make the sender wait
    box := Mailbox->New(2, Mailbox->Policy->REJECT);
    each(i : 3) {
      status := box->Send("message {$i}");
      if(status = Mailbox->Status->OK) {
        "message {$i}: queued"->PrintLine();
      }
      else {
        "message {$i}: refused"->PrintLine();
      };
    };
    "waiting: {$(box->Size())}"->PrintLine();
  }
}
```

```text
$ obc -src mailbox.obs -lib gen_collect,concurrent,actor
$ obr mailbox.obe
message 0: queued
message 1: queued
message 2: refused
waiting: 2
```

For a supervised actor, set the same limit with `ChildSpec->SetMailbox(capacity, policy)`.

## Run agents as actors

The `actor_agents` library puts an [agent](agent.md) behind an actor, so a team of agents gets supervision.

```ruby
use System.Actor, API.Agent, API.AI, Collection;

# makes the agent an actor runs; a restart calls this again
class Writer implements AgentBuilder {
  New() {
  }

  method : public : Build() ~ Agent {
    # a stand-in model; use a real backend here
    script : Vector<AiReply> := [AiReply->Say("Draft ready.")];
    return Agent->New(ScriptedModel->New(script), ToolRegistry->New());
  }
}

class Crew {
  function : Main(args : String[]) ~ Nil {
    team := Supervisor->New("crew", SupervisorStrategy->Kind->ONE_FOR_ONE, 3, 60);
    # true: a run that does not finish fails the actor, so it is restarted
    team->AddChild(ChildSpec->New("writer", AgentActorFactory->New(Writer->New(), true), ChildSpec->Restart->TRANSIENT, 5000));
    team->Start();

    # send the prompt as a question and wait for the agent's result
    reply := team->GetChild("writer")->Call("Write one line.", 10000);
    result := reply->GetValue()->As(AgentResult);
    result->GetText()->PrintLine();

    team->Stop();
    team->Join(5000);
  }
}
```

```text
$ obc -src crew.obs -lib gen_collect,concurrent,actor,actor_agents,agent,ai_api,llm_util,regex,net,json,cipher,misc
$ obr crew.obe
Draft ready.
```

## Main classes

| Class | What you do with it |
|---|---|
| `ActorBehavior`, `BehaviorFactory` | write what an actor does, and how to make a fresh one |
| `Actor` | `Send`, `Call`, `Monitor`, `Stop` |
| `Supervisor`, `ChildSpec`, `SupervisorStrategy` | restart failed actors: one-for-one, one-for-all or rest-for-one |
| `Mailbox` | a bounded queue between threads: `Send`, `Receive`, `Size` |
| `AgentActorFactory`, `AgentBuilder` (`actor_agents`) | run `API.Agent` agents as actors |

## More

- [AI guide: actors and supervision](../AI.md#actors-and-supervision-systemactor)
- Longer programs: [`actors_35.obs`](../../programs/deploy/actors_35.obs), [`actor_supervision_demo.obs`](../../programs/examples/actor_supervision_demo.obs)
- [API reference: `Actor`](https://www.objeck.org/api/latest/system.actor-actor.html)
- Source: [`actor.obs`](../../core/compiler/lib_src/actor.obs), [`actor_agents.obs`](../../core/compiler/lib_src/actor_agents.obs)

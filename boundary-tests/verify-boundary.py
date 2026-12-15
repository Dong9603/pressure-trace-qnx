"""Independent finite-window reference and QNX event-reader checks."""
import csv
import json
import sys
from collections import Counter
from pathlib import Path

def check(value, message):
    if not value:
        raise ValueError(str(message))

def rows(path):
    with path.open(newline="",encoding="utf-8-sig") as f:
        yield from csv.DictReader(f)

def bits(pattern):
    return tuple((pattern>>i)&1 for i in range(6))

def first(indices, default=6):
    return next(iter(indices),default)

def reference(suite,a,b):
    if suite=="standby":
        # Index of the second joint good reading, within the four-sample grace.
        good=[p and r for p,r in zip(a,b)]
        confirmed=first(i for i in (1,2,3) if good[i-1] and good[i])
        stop=(first(i for i in range(confirmed+1,6) if not good[i]) if confirmed<6 else 3)
        phase=[3 if i>=stop else 2 if i>=confirmed else 1 for i in range(6)]
        n=confirmed+1 if confirmed<6 else 4
        return phase,("".join(map(str,a[:n])),"".join(map(str,b[:n])))
    # First stationary indication starts post-lubrication. The first later
    # stationary-and-complete sample can release it. The stop latch stays set.
    stationary=first(i for i in range(6) if not a[i])
    release=first(i for i in range(stationary+1,6) if not a[i] and b[i])
    return [5 if i>=release else 4 if i>=stationary else 3 for i in range(6)],("","")

def audit_sweep(root):
    visited=set()
    summary=Counter()
    for row in rows(root/"sweep.csv"):
        suite=row["suite"]
        ai,bi=int(row["pattern_a"]),int(row["pattern_b"])
        key=(suite,ai,bi)
        check(suite in ("standby","coast") and 0<=ai<64 and 0<=bi<64 and key not in visited,key)
        visited.add(key)
        a,b=bits(ai),bits(bi)
        expected,window=reference(suite,a,b)
        phase=[int(x) for x in row["states"]]
        check(phase==expected,("phase",key))
        check(row["drive"]=="".join(str(int(p in (1,2))) for p in expected),("drive",key))
        check(row["aux"]=="".join(str(int(p in (1,2,3,4))) for p in expected),("aux",key))
        check((row["verify_pressure"],row["verify_running"])==window,("recorded window",key))
        summary[suite+"_cases"]+=1
        if suite=="standby":
            if 2 in phase:
                summary["confirmed"]+=1
                summary["confirmed_on_last_allowed_sample"]+=int(phase.index(2)==3)
            else:
                summary["timed_out"]+=1
                summary["timed_out_with_isolated_joint_good"]+=int(any(x and y for x,y in zip(a[:4],b[:4])))
        else:
            if 5 in phase:
                k=phase.index(5)
                check(not a[k] and b[k],("release signals",key))
                summary["released"]+=1
                summary["later_turning_indication_after_release"]+=int(any(a[k+1:]))
            else:
                summary["still_lubricating_at_end"]+=1
            summary["lube_complete_while_turning_before_release"]+=int(any(p!=5 and x and y for p,x,y in zip(phase,a,b)))
    check(len(visited)==8192,"incomplete exhaustive sweep")
    return dict(summary)

def audit_pair(root):
    source=list(rows(root/"controller.csv")); events=list(rows(root/"reader.csv"))
    samples=list(rows(root/"confirmation.csv")); runs=list(rows(root/"runs.csv"))
    observations={}
    legacy={}
    for tag in ("no_pulse","one_pulse"):
        trial=[r for r in runs if r["scenario"]==tag]
        check(len(trial)==1 and trial[0]["mode"]=="restarted" and trial[0]["killed"]=="1" and
              trial[0]["first_pid"]!=trial[0]["final_pid"],("reader restart",tag))
        control=[r for r in source if r["scenario"]==tag]
        seen=[r for r in events if r["scenario"]==tag]
        w=[r for r in samples if r["scenario"]==tag]
        check([int(r["tick"]) for r in control]==list(range(13)),tag)
        check(len(w)==1 and len(seen)==5 and all(r["kind"]=="event" for r in seen),tag)
        check(all(row["mode"]=="restarted" and row["repeat"]=="1"
                  for row in trial+control+seen+w),("trial identity",tag))
        check(int(trial[0]["first_pid"])>0 and int(trial[0]["final_pid"])>0,
              ("process identifiers",tag))
        published=[(int(row["event_seq"]),int(row["sample"])) for row in control
                   if int(row["event_seq"])!=0]
        check([seq for seq,_ in published]==list(range(1,6)) and int(trial[0]["events"])==5,
              ("published sequence",tag))
        received=[(int(row["first"]),int(row["last"]),int(row["sample"])) for row in seen]
        check(received==[(seq,seq,sample) for seq,sample in published],
              ("reader events vs controller",tag))
        check(all(int(row["sample"])>>12==int(row["tick"]) for row in control),
              ("encoded sample index",tag))
        w=w[0]
        start,end=int(w["from_tick"]),int(w["to_tick"])
        check((start,end)==(3,6) and w["event"]=="3" and control[end]["event_seq"]=="3",
              ("window alignment",tag))
        # The packed snapshot stores drive in bit 1 and auxiliary oil in bit 0.
        check((int(control[end-1]["sample"]) & 3)==3 and (int(control[end]["sample"]) & 3)==1,
              ("drive removed, auxiliary lubrication retained",tag))
        external=[int(r["sample"]) for r in control[start:end+1]]
        check(w["pressure"]=="".join(str(n>>5 & 1) for n in external) and
              w["running"]=="".join(str(n>>4 & 1) for n in external),("raw control comparison",tag))
        check(w["pressure"]==("0100" if tag=="one_pulse" else "0000") and w["running"]=="1111",("injected signals",tag))
        legacy[tag]=[(r["kind"],r["first"],r["last"],r["sample"]) for r in seen]
        observations[tag]={"event":int(w["event"]),"from":start,"to":end,"pressure":w["pressure"],"running":w["running"]}
    check(legacy["no_pulse"]==legacy["one_pulse"],"legacy histories differ")
    check(len(events)==10 and len(source)==26 and len(samples)==2 and len(runs)==2,"unexpected pair rows")
    return observations

if __name__=="__main__":
    root=Path(sys.argv[1])
    answer={"sweep":audit_sweep(root),"sample_steps":49152,"restarted_reader_pair":audit_pair(root),
            "legacy_event_sequences_equal":True}
    (root/"verified.json").write_text(json.dumps(answer,indent=2),encoding="utf-8")
    print(json.dumps(answer))

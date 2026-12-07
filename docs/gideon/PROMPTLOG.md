# Gideon Rank - enkakumon Prompt Log


A number of these logs come from cases close to the end of the development cycle, since they were the easiest to retrieve and comment on as they were still fresh in my memory.

### 1. Speaker and voice debugging loop

**Prompts:**

> The voice button shows only "--" and when tapped, only briefly flashes to off/on. Why is this?  
> The voice button works but there is no audio, and the animation never happens.  
> I'm seeing errors like this: Dec 06 20:10:58 enkakumon python[776798]: enkakumon-ui: voice: [Errno 2] No such file or directory: 'espeak-ng'  
> The speaker works. Reduce its default volume to half and, if possible, deactivate it while not playing audio; it makes a lot of static.  

I assumed that the options menu's voice toggle button displaying "--" was an intentional placeholder. Claude, however, traced the "--" to an old daemon build still running on the Pi. `git pull` had updated the Python UI but not the compiled daemon, so it ignored `set voice`. `espeak-ng` is a lightweight TTS model that Claude suggested as a good option, and it seems I also just forgot to install it altogether. Looking back, I probably should have just installed it immediately after reading that error rather than going to Claude. For the static, I ultimately decided to halve the volume (also because the voice itself was very loud and kind of scary). Claude suggested two different hardware tests to see if the Pi was causing the issue, one of which I performed, ultimately deciding the static was a negligible issue.


### 2. Revising voice feature

**Prompt:**

> The microphone clash is unimportant. The voice on/off setting should be added. eSpeak NG is a good model to use; a maximally robotic voice would be best. The speaking animation should only be played while speaking, and animating at more than 1fps is fine.
> The device currently has a small speaker connected to it, which should be usable for the speaking sound. If not, explain why.

These prompts were my answers to Claude's suggested approach for implementing TTS for narrating the pet's dialogue. It suggested a few TTS models, and I selected `espeak-ng` for its small size. I had also created a few new sprites for the pet that could serve as a speaking animation (which I had already informed Claude on how to use) and instructed it to animate them at 2fps. Later I decided to increase it to 4fps.  
Claude also noted that it did not know how to output audio. I informed it that a speaker was already wired, and we eventually got the correct GPIO working and properly connected the speaker.


### 3. SD card failure during manual I2C fault testing

**Prompts:**

> Truncated excerpt of another error when doing manual I2C testing:
>
> ```
> /home/enkakumon/enkakumon/tools/faultinject.sh: line 76: /usr/bin/sleep: Input/output error
> /home/enkakumon/enkakumon/tools/faultinject.sh: line 42: /usr/bin/date: Input/output error
> /home/enkakumon/enkakumon/tools/faultinject.sh: line 42: /home/enkakumon/enkakumon/logs/faults/20261204-015459/cases/M1.log: Input/output error
> /home/enkakumon/enkakumon/tools/lib.sh: line 13: /usr/bin/date: Input/output error
> []   -> FAIL: running: yes; failure lines ; recovered lines
> /home/enkakumon/enkakumon/tools/faultinject.sh: line 98: /home/enkakumon/enkakumon/logs/faults/20261204-015459/report.md: Input/output error
> /home/enkakumon/enkakumon/tools/faultinject.sh: line 95: /home/enkakumon/enkakumon/logs/faults/20261204-015459/.sections.md: Input/output error
> /home/enkakumon/enkakumon/tools/faultinject.sh: error reading input file: Input/output error
> tools/lib.sh: line 13: /usr/bin/date: Input/output error
> [] !!! fault injection failed (exit 2)
> tools/full-benchmark.sh: error reading input file: Input/output error
> ```

> Manual tests for this are too dicey. What does running the command without the manual setting mean?

This error occured when I attempted to unplug part of the I2C sensor chain during a fault insertion test, and it scared me a bit since it was far from what I expected. Claude read the errors as an SD card fault and not an issue with software. It suspected a power dip from hot-plugging the sensor cable, which made sense in retrospect, given how unstable my old microSD might be. It suggested some safer ways to retry that test, but I ultimately decided that manual testing would be too risky and probably not a great use of my time. I decided to prioritize simulated fault insertions for sensors instead.


### 4. History lost on restart

**Prompts:**

> I noticed an apparent bug with this system's memory, which should extend at least 48 hours into the past. On a recent restart, all of it seems to have been lost. Why is this?


I made a rather vague prompt here due to a really confusing issue involving old data simply not showing up on the UI's graphs, which troubled me given that having at least 48 hours of data visible in the UI is quite important. Claude listed three likely causes and the Pi commands to tell them apart. According to it, one cause was a `history.bin` owned by root, which the service user can't write, so history was kept in RAM and then got wiped when the Pi rebooted. For prevention it proposed two changes: an `ExecStartPre` line in `enkakumon.service` that restores the files' ownership before each start, and a check that makes the daemon refuse to run as root. I decided to only accept the first since the second felt like an overreach but gratefully, it worked just as I had hoped.


### 5. Evaluation logging minimization

**Prompt:**

> Simplify the aproach of this logging to its core function. An excessive amount of detail is unnecessary; only the minimum amount of information necessary to answer the above-required questions is needed. Strip out anything that supplies information of minor relevance.

My first attempt at getting Claude to design a system for harvesting all the information necessary for the evaluation met, as these kinds of things always somehow do, with a whole lot of very noisy code. Claude proposed a more stripped down design; one per-cycle CSV from the daemon and one tool script per requirement of the evaluation specifications. It removed a great deal of code, maybe up to half, and still left behind enough testing that I still wonder if it's a little too noisy. At least the data I got at the end of the soak was enough, either way.


### 6. Review of Navin's `m3-pet-health` branch

**Prompt:**

> Take a look at the changes in the branch m3-pet-health. Are they consistent with currently planned work?

Another barebones prompt, but I had made some plans in `enkakumon daemon.md` (formerly under a different name) that I had asked Navin to make which I hoped had been specifically implemented. Claude compared Navin's branch with the doc and found that it implemented the older plan's rules. Specifically it found a `mood` model, a black background with tinted sprites, and tap-anywhere screen cycling, which were all things that worked but which I hadn't necessarily envisioned. Claude helpfully identified which parts of the plan could be kept. At the end of the day, I decided it would be best to merge (which I did, after a few kinks) and then make my own fixes on top in order to ensure the UI was just right.  
At this point, Navin had been working off of the old `enkakumon daemon.md` and not `enkakumon ux.md`, which I made later, so Claude's help figuring out what from the daemon could be kept and what needed to change on the UI side was very convenient.

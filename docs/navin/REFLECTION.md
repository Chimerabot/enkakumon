# REFLECTION — Navin Mani

CS370 term project (enkakumon). One page (handout §12). Write it in your
own words near the end of the project; keep notes here as things happen.

## Where the agent was most reliable against real hardware

<!-- Examples to consider: datasheet conversions and CRC vectors that
     passed unit tests; parts of the daemon that worked on the Pi first try. -->

## Where the agent was least reliable against real hardware

<!-- Example to consider: the LSM6DSOX pedometer registers copied from the
     Adafruit driver (fixed by Gideon in 9d1f29e). -->

## A bug the agent introduced that I caught, and how



**How I caught it:**
When I ran the test suite, the sleeping pet test (`test_pet.c:438–451`) failed with health at 79 instead of 78. I traced the numbers through the run instead of changing the check to make it pass.

**The test with the pet asleep:**
* Sends one reading with `motion = 1.5` to wake the pet.
* Sends bad air for a full minute, expecting health to drop from 80 to 78 (-2 for bad air), but it ended at 79.

**Why it was 79 and not 78:**
The waking motion was the only motion sample recorded in that minute, so the average was 1.5, well above the 0.5 threshold, giving the pet an unintended +1 activity bonus (-2 + 1 = -1).

**Where the agent's mistake was:**
The test comment claimed health drops "whether the waking call itself counts or not." That was wrong because the waking call did matter, and counting its motion awarded the +1, which made the test fail. Waking up is just the user picking up or shaking the device, not exercise, so it shouldn't count toward activity.

**The fix:**
* **My code:** In the wake branch, added `update_mood(p); return;` right after `reset_minute(p);` so the waking call exits before being recorded as a sample.
* **Test:** The agent clarified the comment to state the waking call is not an activity sample, keeping the `== 78` check.

**What I learned:**
When a test fails, you shouldn't just tweak the assertion or weaken the check to get green tests. Tracing why the math was off showed me the test was right, and fixing the actual logic kept bad data from sneaking into the minute readings.

## Notes as we go
- "Nov 17- 18: wrote all Step 3 rules; tests green."


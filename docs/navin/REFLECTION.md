# REFLECTION — Navin Mani

CS370 term project (enkakumon). One page (handout §12). Write it in your
own words near the end of the project; keep notes here as things happen.

## Where the agent was most reliable against real hardware

The I2C sensor chain worked on the first try, reading all four sensors on the bus: the SCD40, SGP40, APDS9960, and LSM6DSOX. I know this because Gideon confirmed it, and the git history shows `sensors.c` only had two occurrences of changes afterward. Once for the pedometer fix and once to add color readings. The agent was reliable here because the datasheets were clear and easy to follow. Its CRC math and byte conversions could be checked with `make test` right on the lab machine before anything ran on the Pi.

## Where the agent was least reliable against real hardware

The agent was least reliable when dealing with the LSM6DSOX pedometer registers. Unlike the other sensors, the pedometer configuration wasn't in a simple command table, so the agent had to rely on memory for the register addresses and cautioned that it wasn't certain. It actually recommended the correct datasheet registers, but because it couldn't verify its own claim without the document or hardware present, it also offered the option to mirror the Adafruit driver from our plan. I chose to stick with the plan, which meant we shipped code we suspected wouldn't work, and Gideon later had to patch it on the Pi (9d1f29e) using the exact registers the agent had originally suggested. The unreliability here wasn't bad intuition, but the inability to verify hardware registers off the Pi. Next time, whenever the agent marks hardware details as uncertain, I will check the datasheet directly or test on the Pi before committing.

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


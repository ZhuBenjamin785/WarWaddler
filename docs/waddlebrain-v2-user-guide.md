# WaddleBrain V2 user guide

WarWaddler records passive Wi-Fi and BLE observations and the GPS receiver's route when a fix is available. WaddleBrain can learn which operating profile gives better recorded utility under similar conditions. A GPS outage can leave a window untrainable while the survey continues.

## Choose a mode and start a waddle

Power-on and brain restore start in **Manual**. Press **L** to cycle **Manual → Learning → Shadow → Autonomous → Manual**. Press **R** to start or stop a waddle. For a mapped route, wait for **GPS OK** before starting. Use **P** to choose Economy, Balanced or Performance at the next safe scan boundary.

| Mode | What happens during an eligible evaluation |
|---|---|
| Manual | The selected profile runs and evaluations remain available for inspection. Learning stays off. |
| Learning | The selected profile runs. Eligible outcomes update the brain. |
| Shadow | Eligible outcomes update the brain. The device proposes a profile and you retain control with **P**. |
| Autonomous | The device can request a profile at an evaluation boundary. Dwell, eligibility, context and recording safeguards govern whether it applies. Press **P** to cancel automation, return to Manual, and cycle the profile. Press **L** to leave Autonomous without changing the profile. |

For supervised training, choose **Learning**, start a waddle, and leave the profile steady long enough for several 60-second windows. At a new waddle the radio context needs time to warm up. Repeat under comparable conditions with different profiles and on different outings. A change of mode, profile or environment can make a window ineligible. Sightings, duplicates and RSSI do not directly award utility.

## Read the recommendations

Press **I** to open WaddleBrain and use **,** and **/** to move through its pages. Page 6 shows evaluation progress and reward components. Pages 7–8 show learning and the current context's estimates. Page 9 shows Shadow's suggestion. Pages 11–12 show Autonomous decisions and protection.

- **Unknown** or **Limited** means current evidence is sparse, stale or concentrated. A fallback or exploration proposal can still appear. **Developing** and **Established** describe evidence strength. They are heuristic categories.
- A **stale** probe rechecks a previously observed eligible profile. A **coverage** probe samples a poorly observed option. An **uncertainty** probe considers a plausible challenger. The controller can hold the current profile after any proposal.
- **Lifetime utility** includes accepted history. **Recent utility** responds to newly observed behavior. A historical prior is limited until new outcomes establish recent evidence. A decision score can include a probe bonus.

On Windows, open **WaddleBrain** from the WarWaddler toolbar. Import a recording, diagnostic file, or brain under **Import files**. **Import folder / microSD** includes diagnostic sidecars and model files. **Learning Analytics** shows lifetime and recent evidence. **Session Analysis** shows recorded decisions, actual transitions, and failure attribution. **Profile Performance** shows complete scores, accepted utility including terminal zeroes, and the share of evaluations used. The USB recordings importer transfers observation files. Use a copy of the microSD folder for the intelligence sidecars and brains.

## Save, export, restore, and recover

On **I → page 13**, press **S** to save the current brain or **E** to export a snapshot to `/WaddleBrain/Exports/BrainNNN.bin`. Save before powering off when the page shows unsaved data. The firmware also checkpoints dirty learning during a waddle and after a normal stop.

To restore an exported brain, use **Brain Management → Prepare card restore** in Windows with the intended microSD card. The viewer backs up existing slots and stages `/WaddleBrain/Import.bin`. You can also copy a compatible export there yourself. Stop the waddle, open page 13, and press **U** to preview the import. Press **Enter** to replace the active model or **Esc** to cancel. Use **B** to preview a compatible backup, or **X** to preview a reset, with the same confirmation. Archived snapshots can be exported from Windows. Current format 4 requires firmware 1.2.5 or later to restore.

After a recording fault or service deadline, check the Status and WaddleBrain pages. Keep automation in Manual while you verify the card and receiver. Allow a restricted profile's cooldown to expire and confirm that recording is healthy before selecting it again. Inspect the session and incident in Windows. If the model cannot load, keep a copy of the card files and inspect the backup from Brain Management before confirming any replacement.

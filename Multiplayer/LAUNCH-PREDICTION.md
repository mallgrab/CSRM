# Predicting guest Launch pickup and release in Control LAN

Take the split used by [Roblox's Boneheads sample](https://create.roblox.com/docs/resources/boneheads/character-controller): the host decides **which body is held**; once the guest knows that decision, the guest can show **releasing that body** immediately. The host's native idle selection also lets the guest preview the start of pickup on a local press. The host still runs the native Launch ability and owns the resulting physics, damage, and fractures.

The preview covers one intact, single-body prop. The host view and all gameplay collision queries continue to use authoritative poses. The guest can see the prop start moving before its collider moves.

## Predict the initial pickup

The host sends the native idle selector's pre-press candidate and its camera in the prop footer. This hint does not confirm a grab. On the local Launch press, use it only if the ability is available, the hint and camera still match, and the same intact body is loaded. Start a bounded upward mesh lift on the next local fixed step. Use the existing contact sweep, allowing the upward lift to leave its supporting surface.

When the host confirms that same body under a new hold serial, the authoritative lift consumes the remaining visual offset. Bound the wait for confirmation and the subsequent playout window separately. If the host picks a different body, the press is cancelled, or the hint never becomes a hold, return the previewed mesh to the authoritative pose. An unconfirmed pickup never authorizes a predicted throw.

## 1. Confirm the held body

On the host's fixed gameplay update, publish a confirmation after the native ability has committed the grab and the selected rigid handle resolves to a live collision package and body. A candidate, a button press, and a nearby prop moving are not sufficient evidence of a grab.

Use the body identity already understood by [`PropMotion`](PropMotion.h): level generation, normalized prop ID, archetype, body anchor chunk, and current topology identity. Add a monotonically increasing **hold serial** per player session, issued on each new grab. It distinguishes throwing the same prop twice in the same level. Resolve native handles and pointers locally; never send them across the network.

Send the current hold as repeatable state, including an explicit cleared state. Version it so a late confirmation cannot resurrect a cleared or replaced hold. The guest may predict only if the confirmation is current and the matching replica is loaded with the expected topology. If the guest releases before confirmation arrives, use the normal host-driven throw and do not start a late preview.

## 2. Simulate the release immediately on the guest

When the locally sampled Launch button falls, use the same release input frame that will be sent to the host. Record its `inputIndex`, camera transform, and confirmed hold serial once. Render input can repeat, and movement reconciliation can replay commands, so neither should start a second preview. Send the usual Launch input through the normal path; the preview never sends a separate throw command or a client-computed hit.

Seed a short-lived local flight simulation for that body:

1. Use the release frame's camera to determine the aim point, then derive the throw direction from the replica's fixed-step body pose toward that point. Add only the predicted displacement to the **currently displayed mesh pose**. The prop can keep moving as authoritative held poses arrive, and its body-to-mesh offset stays in the native render path.
2. Advance the predicted displacement for **two 30 Hz steps** using the measured early release ramp and scene gravity, then interpolate for rendering. The native throw accelerates steeply after that and its spin varies; those follow the authority stream. [`PropMotionSample`](PropMotion.h) carries poses, so this preview doesn't add velocity to every prop packet.
3. Use the native scene sweep with an expanded actor bounds box to stop the preview before it crosses geometry or reaches a possible local dynamic contact. If the two steps finish before the host's release pose arrives, retain the small displacement for at most **450 ms from the local release** so the native input queue and buffered prop stream can catch up. Contacts, ricochets, and fractures play out from the host's stream.

Use the predicted transform only for the owning guest's render pose, after native interpolation. Keep one visible mesh for the prop. Let the usual replica path continue to update the real collider and its recorded transforms underneath; a predicted pose must never become the next authoritative interpolation sample. This avoids having the prediction and the existing pose application both move the same actor.

## 3. Report and reconcile the native result

Have the host report a terminal result for the hold serial. **Released** means the native release actually moved the identified body into flight: verify the body and record the first authoritative physics capture tick for that release. A transport ACK or an ability effect does not establish release. **Cancelled** covers a dropped, invalidated, or rejected hold once the host knows it cannot release. Include the consumed `inputIndex` if it can be attributed to the actual edge; the native input queue can coalesce edges, so don't assume the published command index alone proves attribution. For one throw per hold, the hold serial and body key provide the primary correlation.

Reserve a small bounded record in the existing gameplay footer and prioritize the released body's first usable absolute pose in the existing prop-motion budget. Retry the result until delivery is confirmed or its bounded retention window expires. A newer hold can supersede an older hold without erasing its pending result. Handle duplicates idempotently; if the result and pose arrive in either order, require both before accepting the handoff. Keep the normal packet cutoff and topology validation.

On the guest:

| What arrives | What to do |
|---|---|
| Matching release and a same-body, same-topology sample at or after the release capture tick | When the last held sample is available, compare the authoritative and predicted **displacement at the same age since release**. Map the first host post-step capture to the first predicted post-step; do not subtract a guest tick from a host tick. As normal playout reaches the matching segment, keep only the part of the render lead that authority hasn't covered. Fade any remainder out within 50 ms when the sweep is clear. |
| Cancelled, different body, fracture, unload, travel, disconnect, or loss of the controlling avatar | Clear the render override and use the authoritative path. Discard history for the invalid hold; never blend the intact mesh into a shard or carry a preview into a new level. |
| Result or usable pose is late, or the correction is large | Stop advancing at the cap and hand back to the latest usable authority pose. Do not chase an old pre-release sample while a valid preview is active. If continued extrapolation or blending would put the prop through geometry, restore the authoritative pose. |

The host's simulation does not rewind. The guest comparison is for presentation correction; rolling back the guest's shared PhysX scene is outside this first implementation.

## Code and implementation order

1. **Observe before predicting.** Identify a supported way to observe the committed hold and the native release with the resolved body. The documented host aim fix and the companion's velocity trace are useful references, but neither establishes that a reusable guest release or rollback API exists. Verify that before adopting a replacement. Run the new hold/result path in diagnostics first.
2. **Route the state.** Use [`Streaming.cpp`](Streaming.cpp) for the bounded footer. Keep network ingestion as data only. Resolve live packages and step the preview at an appropriate fixed update. [`Physics.cpp`](Physics.cpp) already brackets `capturePropMotion()` after the authoritative step and `applyPropMotion()` before the presentation step. Clear preview state with the same level/session lifecycle. Key the preview by body identity rather than retaining a pointer across frames.
3. **Add the render override last.** Choose a render-only path that can use the native mesh offset without replacing `PropMotion.cpp`'s kinematic target, recorded poses, or fracture reconstruction. The existing code does not establish a safe per-prop render override for this purpose; that is an integration point to verify before enabling the feature.

## Acceptance tests

Extend the [existing prop trace](tests/PropTrace.cpp) to correlate hold serial, body key, release input, prediction start, authoritative release and first pose, handoff, and cancellation reason. Record visible mesh, live collider, and authoritative state separately.

- **Clean flight, 100 ms RTT:** after a confirmed hold, turn the guest camera away from the host and release. Require visible motion by the first rendered frame after the next local fixed step, before the authoritative release sample arrives. Verify the same body and compare flight at matching ages; measure the correction at handoff.
- **Pickup, 100 ms RTT:** confirm the candidate was advertised before the press. Compare the previewed mesh with the native mesh and live collider before the hold confirmation. Verify that only the matching confirmed body keeps the lift, that a short tap or changed selection restores the mesh, and that release can still predict the confirmed prop.
- **Contention and timing:** release before confirmation, contest a grab, re-grab the same prop, and repeat under jitter, packet loss, and reordered or duplicated samples. Verify one preview per hold, no late preview on a lost grab, and no new native throw generated by prediction.
- **Impact and lifecycle:** hit a wall, a moving body, and a breakable prop; travel or stream out during a preview. The pilot must stop speculative flight at uncertain contact. The host determines the actual impact and fracture. Once settled, use the existing acceptance targets against authority: sampled collider error at most **0.001 units / 0.1°**, and matching mesh and fracture layout on both views.
- **Regression:** an ordinary host throw and a guest throw with prediction disabled should still follow the existing authoritative path. Compare at both 60 and 30 FPS to catch assumptions about render timing.

Set `CSRM_NO_LAUNCH_PREDICTION=1` on the guest to compare both pickup and release against the host-driven view. With `CSRM_PROP_TRACE` enabled, correlate `pickup-input`, `pickup-visible`, `pickup-confirmed`, `pickup-handoff` and the corresponding release records with the companion's collider, mesh, motion, and topology samples using QPC. Use `receive-motion` and the confirmed release tick to find the first pose arrival: the `release-pose-received` LAN event only labels samples received once the guest knows the result. Implementation findings and fixture results are in [the multiplayer notes](../RE/MULTIPLAYER-NOTES.md).

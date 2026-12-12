# Egoboard Usability Research Protocol

Status: protocol and templates prepared; no participant sessions have been run.

## Purpose

Observe where people lose time or confidence in Egoboard's first capture and
retrieval, search and filter recovery, organization and undo, privacy controls,
and backup/restore flows. Use findings to prioritize later P9 work. This is an
exploratory study, not a statistically representative evaluation.

## Study plan

- Target 6–8 volunteer participants for the first round.
- Recruit a mix of first-time and experienced Egoboard users. Include at least
  two people who prefer keyboard-only operation and invite assistive-technology
  users, including screen-reader users, where available.
- Run sessions on Plasma Wayland first. Record the compositor and scale factor.
  Defer X11-specific sessions to P9-31.
- Use one facilitator and one observer when possible. The observer records
  structured task outcomes; the facilitator reads the prompts and avoids
  coaching.
- Rotate task order across sessions and record the order used.
- Do not record audio, video, screenshots, clipboard payloads, participant
  names, contact details, or identifying quotations.

The target size and cohort are planning goals, not a claim that the sample
represents all Egoboard users. If accessibility participants or the target
sample size are unavailable, record that limitation and do not infer their
experience from other participants.

## Consent and privacy

Before each session, explain the tasks, the observations collected, and the
privacy limits below. Ask for explicit consent to take structured notes. A
participant may skip any task or stop at any time. Record consent only as
`yes`/`no` against a random session code; do not record a signature or identity.

Use a fresh, isolated Egoboard profile and a temporary local test pad. Verify
that the app points to the temporary configuration and data directories before
copying anything. Populate the profile only with the synthetic fixtures in
this protocol. Never ask participants to copy personal material or use their
normal clipboard history. Keep notes local, do not sync or upload them, and
remove the temporary profile and raw notes after the de-identified findings
have been reviewed.

If consent is declined, do not start or retain session notes. Participants may
withdraw while their notes are still associated with the temporary session
code; explain that findings already aggregated without a link to that code
cannot be individually removed.

## Synthetic fixtures

Use only synthetic content. Give each session a random suffix so the entries
are easy to distinguish:

- Plain text: `EGO-RESEARCH-<suffix> — sample retrieval note`
- Rich text: `<p>Research fixture <strong>sample-<suffix></strong></p>`
- Fake sensitive value: `fake_secret_for_privacy_test_<suffix>`
- Group name: `Research <suffix>`
- Temporary files: `research-a-<suffix>.txt` and `research-b-<suffix>.txt`

The fake sensitive value is not a credential. Do not replace it with a real
token, password, card number, or personal data.

## Session procedure

1. Confirm consent and create a random code such as `S-7F3A`. Do not create a
   participant identifier that can be linked to a person.
2. Start a fresh isolated profile and confirm that it contains only the
   synthetic fixtures. Record app version, desktop session, compositor,
   display scale, input method, and assistive technology in use. Do not record
   window titles or unrelated application details.
3. Read each task prompt verbatim. Ask the participant to think aloud only if
   they are comfortable. Do not demonstrate a control or explain the intended
   route before the task.
4. Start elapsed-time measurement after reading the prompt. Stop when the
   participant says the task is complete or chooses to stop. Record any help
   given and whether the outcome was independent, assisted, or incomplete.
5. After each task, ask for confidence from 1 (not confident) to 5 (very
   confident). Record the number only.
6. At the end, ask which task felt least clear and why. Record a short
   paraphrase without names, clipboard content, or identifying details.
7. Close Egoboard, delete the temporary profile, and review notes for accidental
   personal data before retaining them.

## Task prompts and success criteria

| ID | Read to the participant | Success evidence |
|---|---|---|
| T1 Capture and retrieve | “Copy the sample retrieval note from the test pad. Find it in Egoboard and paste it back into the test pad.” | The matching synthetic entry is found and pasted. |
| T2 Search and recover | “Find the rich-text research fixture. Narrow the history to text entries, then return to the full history with the fixture available again.” | The participant locates the fixture, applies a type filter, and clears or reverses the filter without losing the entry. |
| T3 Organize and undo | “Pin the sample retrieval note and put it in the Research group. Delete it, then restore it.” | The participant pins and groups the entry, deletes it, and restores it through the available undo path. Verify the entry and its organization state after restore. |
| T4 Privacy controls | “Use Egoboard's privacy controls so the fake sensitive value is not kept as readable text. Copy the fake value from the test pad and check the resulting history and preview.” | The value is excluded or redacted according to the configured policy and is not shown as readable text. |
| T5 Backup and restore | “Back up this test history, clear the temporary history, and restore the backup.” | The backup completes and the synthetic entry is present after restore. |

For T5, confirm the profile is isolated before clearing history. If the backup or
restore flow offers a choice, record the participant's choice without coaching.

## Observation template

Copy this blank template once per session. Use only a random session code.

```text
Session code:
Consent to structured notes: yes / no
Study month:
Egoboard version:
Desktop session: Plasma Wayland / other
Compositor and version:
Scale factor:
Input: keyboard / mouse / touch (observed)
Assistive technology: none / used (name only if needed to reproduce behavior)
Task order:

For each task:
  Task ID:
  Outcome: independent / assisted / incomplete / skipped
  Elapsed seconds:
  Errors or recoveries (count and UI step only):
  Assistance given (none / prompt repeated / neutral hint / direct help):
  Confidence (1–5):
  Observation (short, de-identified paraphrase; no clipboard text):

Least clear task and reason (paraphrase):
Protocol deviations or environment issues:
Reviewer checked notes for personal data: yes / no
Temporary profile removed: yes / no
```

## Findings register template

Create one register after reviewing the de-identified session notes. Include
negative and successful observations so later decisions do not overstate a
single failure. Keep evidence linked only by random session codes.

| Finding ID | Task and reproducible UI step | Evidence session codes and count | Outcome pattern | Impact | Confidence | Candidate milestone | Disposition |
|---|---|---|---|---|---|---|---|
| P9-19-F01 |  |  |  |  |  |  |  |

For each finding, state the observed behavior, the expected task outcome, how
many sessions showed it, and any conflicting evidence. Use `high`, `medium`, or
`low` confidence and explain the sample limit. Do not include raw clipboard
content, participant identifiers, source-app/window names, local paths, or
unreviewed diagnostic output. Link accepted findings to a later P9 milestone;
record deferred or no-change decisions with their reason.

## Reporting and completion

The study report should summarize the sample size and cohort limits, environment
and task order, task completion and confidence patterns, reproducible findings,
and resulting priorities. Report counts with denominators (for example, “2 of 6
sessions”), not percentages without the sample size. No sessions or findings
are claimed until the templates contain reviewed evidence.

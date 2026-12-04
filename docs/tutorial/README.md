# Tutorial: from a PyTorch kernel to a system

A talk of about an hour with two live demos, for people new to this repository. Most will know RTL and HLS or another
simulator, and few will know SST. It covers why the system exists, the projects and branches it needs, the flow from
PyTorch to SST, what each script writes, the three paths, calling a kernel from your own program, and what to expect.

Use it to introduce someone to the whole flow in one sitting. To learn one step in depth, the docs it points to are
the reference: [Overview](../Overview.md) first, then a HOWTO.

| File | What it is |
|---|---|
| [`outline.md`](outline.md) | the talk section by section, with timings, both demos and the presenter's checklist |
| `deck/` | the slides' source: `deck.json` (order and sections), `deck.css` (the shared style), `slides/<id>.html` (one slide each, with speaker notes in its `<aside>`) |

The deck is a Claude Slides artifact; `deck/` is its `project/` folder. The slide `why` shows
[`flow_and_hosts.svg`](../img/flow_and_hosts.svg) through the artifact's uploaded copy (`/_blob/…`), so that image
shows only in the artifact.

## Before giving it

The cover slide's speaker notes hold the checklist: a clean `build/gemm` for Demo 1, the kernels Demo 2 needs already
built, and a dry run to time both demos. Its numbers come from [Results](../Results.md); when `scripts/results.sh`
gives new ones, update the results and Demo 2 slides to match.

# Move files

One file per character: what each move cancels into, with the frame window and whether it holds on hit, on block or
on whiff, and the fastest input for each move. Tested by hand in training mode and edited here directly; git history
says who changed what. The layout is explained at the top of `tools/companion/movefile.py`.

Start one with `python tools/movedata/seed_moves.py <Character>` (drafts from the measurer), check it with
`python tools/movedata/check_moves.py <Character>`. See `tools/movedata/README.md`.

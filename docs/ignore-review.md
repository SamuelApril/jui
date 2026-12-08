# Smart Ignore review

Smart Ignore produces a repository-scoped review of file and rule proposals.
The workspace review displays selectable rule groups beside the proposed
`.gitignore` text and preserves the pending draft in its caller. Use the
visible rule filters to find recommendations, decisions, and covered rules.
At narrow widths, switch between Exclusions and Preview. The review accepts
selected changes and passes application to the repository service. Detection and apply jobs
run outside the UI thread. A current selection can be changed while retaining
the displayed proposal.

The project and Version Control entry points use the same review.
The service checks the target and rule state before applying.
[Smart Ignore workflow](../../JuicerDesktop/docs/version-control/smart-ignore.md) ·
[Native repository controls](../../JuicerDesktop/src/ui/version_control/README.md)

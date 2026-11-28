Read AGENTS.md.

Two things in it are easy to miss and expensive to get wrong:

- **Section "Cross-app agent format".** Every new policy uses the 131-observation / 28-action role-ordered
  interface, takes its numbers from the repo's contract loader, exports a plain MLP with no normalisation
  in the graph, and passes the policy guard at the end of export. Authoritative rules:
  `PoPunkouterSoftware/docs/unite/RULES.md`.
- **Legacy policies are grandfathered.** Policies listed as `legacy` in `agents/registry.json` stay runnable
  and are never migrated or promoted. Do not reorder observations so an old brain fits a new loader.

If a creature has no contract in `PoPunkouterSoftware/docs/unite/creatures/`, stop and report it. Do not invent one.

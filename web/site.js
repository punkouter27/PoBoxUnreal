// Version corner on every page; the /diag checks when the page has a #checks table.
(async () => {
  const getJson = async (url) => {
    const r = await fetch(url, { cache: "no-store" });
    if (!r.ok) throw new Error(`${url}: HTTP ${r.status}`);
    return { json: await r.json(), headers: r.headers };
  };

  let version = null;
  try {
    version = (await getJson("version.json")).json;
    document.getElementById("po-version").textContent = `v${version.version}`;
  } catch {
    /* the corner stays empty */
  }

  const body = document.getElementById("checks");
  if (!body) return;
  const rows = [];
  const add = (name, ok, detail) => rows.push({ name, ok, detail });

  add("Build", !!version, version ? `v${version.version}, commit ${version.commit.slice(0, 7)}` : "version.json not served");

  try {
    const r = await fetch("/", { method: "HEAD", cache: "no-store" });
    const live = r.headers.get("x-commit") || "";
    const same = !!version && live === version.commit;
    add("Live commit", same, live ? `X-Commit ${live.slice(0, 7)}${same ? " matches the build" : " differs from the build"}` : "no X-Commit header");
  } catch (e) {
    add("Live commit", false, String(e.message || e));
  }

  try {
    const lock = (await getJson("data/contracts.lock.json")).json;
    for (const c of lock.creatures) {
      const h = c.hashes || c;
      add(`Contract ${c.id}`, true, `v${c.contract_version}, ${c.n_obs} obs / ${c.n_action} actions, MuJoCo ${c.mujoco}, interface ${h.interface_sha256_16}`);
    }
  } catch (e) {
    add("Contract lock", false, String(e.message || e));
  }

  try {
    const reg = (await getJson("data/registry.json")).json;
    const brains = reg.policies || reg.agents || [];
    add("Brains", brains.length > 0, brains.length ? brains.map((b) => `${b.name} (${b.tier}, ${b.portable ? "portable" : "not portable"})`).join("; ") : "no brain listed");
  } catch (e) {
    add("Brain registry", false, String(e.message || e));
  }

  body.replaceChildren(
    ...rows.map(({ name, ok, detail }) => {
      const tr = document.createElement("tr");
      for (const [text, cls] of [[name, ""], [ok ? "OK" : "Problem", ok ? "ok" : "bad"], [detail, ""]]) {
        const td = document.createElement("td");
        td.textContent = text;
        if (cls) td.className = cls;
        tr.append(td);
      }
      return tr;
    })
  );
})();

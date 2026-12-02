# Falcon's site

A small Vite + React + TypeScript page, hosted on Vercel at https://falcon.literaluu.xyz.

```
npm install
npm run dev        # http://localhost:5173
npm run build      # type-checks, then writes dist/
vercel deploy --prod
```

- `src/data.ts`: every number and sentence the page states (the benchmark figures, the caveats, the FAQ). The figures are those of `docs/vs-vanilla.md`,
  `docs/benchmarks/vs-vanilla.json` and `docs/performance.md`; change them together, and say what was and was not measured. There is no frame-rate comparison with vanilla, and the page says so.
- `src/App.tsx`, `src/styles.css`: the page. A product site, not a component showcase: a full-bleed hero, the client, honest measured performance, screenshots, the changelog,
  status and FAQ. The colours are the launcher's, the type is Geist, and there are no animation libraries.
- `public/`: the Falcon icon and four screenshots of Falcon itself.
- `vercel.json`: build settings and headers. In the Vercel project the root directory is `website`.

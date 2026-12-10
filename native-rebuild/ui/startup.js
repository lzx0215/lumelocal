// Prepare the first page while the native parent remains hidden. Carousel
// changes made after startup keep their normal entrance animation.
export async function prepareInitialView(root) {
  const document = root.ownerDocument;
  const view = document.defaultView;
  const previews = [...root.querySelectorAll(".preview.current")];
  const pending = [...root.querySelectorAll("img")].map(image=>image.decode());
  const sources = new Set();
  for (const preview of previews) {
    const value = view.getComputedStyle(preview).getPropertyValue("--image").trim();
    const match = /^url\((?:"([^"]*)"|'([^']*)'|([^)]*))\)$/.exec(value);
    const source = match && (match[1] ?? match[2] ?? match[3]).trim();
    if (source && !sources.has(source)) {
      sources.add(source);
      const image = new view.Image();
      image.src = source;
      pending.push(decode(image));
    }
    for (const animation of preview.getAnimations()) animation.finish();
    preview.style.animation = "none";
  }
  await Promise.all([document.fonts.ready, ...pending]);
  // Let the decoded image and final styles reach the renderer before the
  // trusted native ready command permits the top-level window to be shown.
  await new Promise(resolve => view.requestAnimationFrame(resolve));
  await new Promise(resolve => view.requestAnimationFrame(resolve));
}

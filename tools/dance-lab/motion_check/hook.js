// recording hook (scratch copy only): frame-exact rendering for a headless capture
window.__rec = {
  ready: () => !!(data && figure),
  labels: () => data.clips.filter(c => c.kind === 'engine').map(c => engineLabel(c)),
  select: (label, side) => {
    const c = data.clips.find(c => c.kind === 'engine' && engineLabel(c) === label);
    if (!c) return false;
    selectClip(c);
    setPlaying(false);
    if (figure) figure.rotation.y = side ? Math.PI / 2 : 0;
    return true;
  },
  frames: () => clip.frames,
  fps: () => clip.fps,
  frame: (f) => {
    t = f / clip.fps;
    pose(t);
    updateCaption(f % clip.frames);
    renderer.render(scene, camera);
    return $('caption').textContent;
  }
};

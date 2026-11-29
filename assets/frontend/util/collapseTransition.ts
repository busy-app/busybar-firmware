const COLLAPSE_DURATION_MS = 300;
// Entering and leaving elements share one easing so their combined height changes monotonically.
const COLLAPSE_EASING = 'ease-in-out';

function collapsedFrame (gapPx: number): Keyframe {
  return {
    height: '0px',
    paddingTop: '0px',
    paddingBottom: '0px',
    borderTopWidth: '0px',
    borderBottomWidth: '0px',
    marginBottom: `${-gapPx}px`,
    opacity: 0
  };
}

function expandedFrame (element: HTMLElement): Keyframe {
  const style = getComputedStyle(element);

  return {
    height: `${element.offsetHeight}px`,
    paddingTop: style.paddingTop,
    paddingBottom: style.paddingBottom,
    borderTopWidth: style.borderTopWidth,
    borderBottomWidth: style.borderBottomWidth,
    marginBottom: style.marginBottom,
    opacity: 1
  };
}

function animateCollapse (element: Element, done: () => void, isEntering: boolean, gapPx: number) {
  if (!(element instanceof HTMLElement) || window.matchMedia('(prefers-reduced-motion: reduce)').matches) {
    done();
    return;
  }

  const target = element;
  const frames = [expandedFrame(target), collapsedFrame(gapPx)];
  const animation = target.animate(isEntering ? frames.reverse() : frames, {
    duration: COLLAPSE_DURATION_MS,
    easing: COLLAPSE_EASING,
    fill: isEntering ? 'none' : 'forwards'
  });

  target.style.overflow = 'hidden';

  function finish () {
    target.style.overflow = '';
    done();
  }

  animation.onfinish = finish;
  animation.oncancel = finish;
}

export function collapseTransition (gapPx = 0) {
  return {
    css: false,
    onEnter: (element: Element, done: () => void) => animateCollapse(element, done, true, gapPx),
    onLeave: (element: Element, done: () => void) => animateCollapse(element, done, false, gapPx)
  };
}

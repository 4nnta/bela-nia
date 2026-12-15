// site.js: highlights the side menu's entry for the section on screen.
(function () {
	"use strict";

	const links = Array.from(document.querySelectorAll(".toc a"));
	const targets = links.map(function (link) {
		return document.querySelector(link.getAttribute("href"));
	});
	if (!("IntersectionObserver" in window) || targets.includes(null)) {
		return;
	}

	// After a click on the menu, that entry stays lit while the page
	// scrolls to it (the last sections can't all reach the top).
	let chosen = -1;
	let chosenUntil = 0;

	function highlight() {
		// The current section is the last one whose heading has reached
		// the top of the window; at the very bottom, the last one.
		const line = 140;
		let current = 0;
		targets.forEach(function (target, index) {
			if (target.getBoundingClientRect().top <= line) {
				current = index;
			}
		});
		const bottom = window.innerHeight + window.scrollY
			>= document.documentElement.scrollHeight - 4;
		if (bottom) {
			current = targets.length - 1;
		}
		if (chosen >= 0) {
			if (performance.now() < chosenUntil || bottom) {
				current = chosen;
			} else {
				chosen = -1;
			}
		}
		links.forEach(function (link, index) {
			if (index === current) {
				link.setAttribute("aria-current", "location");
			} else {
				link.removeAttribute("aria-current");
			}
		});
		// Keeps the highlighted entry visible in the phone strip.
		const active = links[current];
		const menu = active.closest(".toc");
		if (menu && menu.scrollWidth > menu.clientWidth) {
			menu.scrollLeft = active.offsetLeft - 16;
		}
	}

	links.forEach(function (link, index) {
		link.addEventListener("click", function () {
			chosen = index;
			chosenUntil = performance.now() + 1200;
			highlight();
		});
	});

	let waiting = false;
	window.addEventListener("scroll", function () {
		// While the page is still scrolling to a clicked entry, keep it.
		if (chosen >= 0 && performance.now() < chosenUntil) {
			chosenUntil = performance.now() + 300;
		}
		if (!waiting) {
			waiting = true;
			requestAnimationFrame(function () {
				waiting = false;
				highlight();
			});
		}
	}, { passive: true });
	window.addEventListener("resize", highlight);
	highlight();
})();

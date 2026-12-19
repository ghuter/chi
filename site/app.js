(() => {
	"use strict";

	/* ---------- Lowering preview: Chi / C segmented tabs ---------- */

	const tabs = Array.from(document.querySelectorAll(".segmented [role='tab']"));
	const panels = Array.from(document.querySelectorAll(".code-panel"));
	const fileName = document.getElementById("lowering-file");
	const fileNote = document.getElementById("lowering-note");
	const codeMeta = {
		"tab-chi": { file: "hello.chi", note: "Chi source" },
		"tab-c": { file: "hello.c0", note: "Generated C" }
	};

	function selectTab(tab, moveFocus) {
		const panelId = tab.getAttribute("aria-controls");

		tabs.forEach((item) => {
			const selected = item === tab;
			item.setAttribute("aria-selected", selected ? "true" : "false");
			item.tabIndex = selected ? 0 : -1;
		});

		panels.forEach((panel) => {
			panel.hidden = panel.id !== panelId;
		});

		const meta = codeMeta[tab.id];
		if (meta && fileName && fileNote) {
			fileName.textContent = meta.file;
			fileNote.textContent = meta.note;
		}

		if (moveFocus) {
			tab.focus();
		}
	}

	tabs.forEach((tab, index) => {
		tab.addEventListener("click", () => selectTab(tab, false));
		tab.addEventListener("keydown", (event) => {
			let next = null;

			if (event.key === "ArrowRight") {
				next = tabs[(index + 1) % tabs.length];
			} else if (event.key === "ArrowLeft") {
				next = tabs[(index - 1 + tabs.length) % tabs.length];
			} else if (event.key === "Home") {
				next = tabs[0];
			} else if (event.key === "End") {
				next = tabs[tabs.length - 1];
			}

			if (next) {
				event.preventDefault();
				selectTab(next, true);
			}
		});
	});

	/* ---------- Current-section indicator (sidebar, toolbar, tab bar) ---------- */

	const sectionNames = {
		overview: "Overview",
		modules: "Modules",
		generics: "Generics",
		library: "Library",
		start: "Get Started"
	};
	const sectionLinks = Array.from(document.querySelectorAll("a[data-section]"));
	const sections = Array.from(document.querySelectorAll("main section[id]"));
	const currentSection = document.getElementById("current-section");
	let current = "overview";
	let frame = 0;

	function setCurrent(id) {
		if (!sectionNames[id] || id === current) {
			return;
		}
		current = id;
		sectionLinks.forEach((link) => {
			if (link.dataset.section === id) {
				link.setAttribute("aria-current", "location");
			} else {
				link.removeAttribute("aria-current");
			}
		});
		if (currentSection) {
			currentSection.textContent = sectionNames[id];
		}
	}

	function updateCurrent() {
		frame = 0;
		if (sections.length === 0) {
			return;
		}

		const atBottom =
			window.innerHeight + window.scrollY >= document.documentElement.scrollHeight - 2;
		if (atBottom) {
			setCurrent(sections[sections.length - 1].id);
			return;
		}

		const threshold = window.innerWidth >= 900 ? 120 : 132;
		let active = sections[0].id;
		sections.forEach((section) => {
			if (section.getBoundingClientRect().top <= threshold) {
				active = section.id;
			}
		});
		setCurrent(active);
	}

	function requestUpdate() {
		if (frame === 0) {
			frame = window.requestAnimationFrame(updateCurrent);
		}
	}

	window.addEventListener("scroll", requestUpdate, { passive: true });
	window.addEventListener("resize", requestUpdate);
	window.addEventListener("load", requestUpdate);
	window.addEventListener("hashchange", requestUpdate);

	/* ---------- Copy Commands ---------- */

	const copyButton = document.getElementById("copy-commands");
	const copyStatus = document.getElementById("copy-status");
	let copyReset = 0;

	async function copyText(text) {
		if (navigator.clipboard && window.isSecureContext) {
			try {
				await navigator.clipboard.writeText(text);
				return true;
			} catch (error) {
				/* Fall through to the selection fallback. */
			}
		}

		const area = document.createElement("textarea");
		area.value = text;
		area.setAttribute("readonly", "");
		area.style.position = "fixed";
		area.style.top = "0";
		area.style.left = "-9999px";
		document.body.appendChild(area);
		area.select();

		let ok = false;
		try {
			ok = document.execCommand("copy");
		} catch (error) {
			ok = false;
		}
		area.remove();
		return ok;
	}

	if (copyButton) {
		copyButton.addEventListener("click", async () => {
			const commands = copyButton.dataset.copy || "";
			const ok = await copyText(commands);

			if (!ok) {
				copyButton.textContent = "Copy Commands";
				if (copyStatus) {
					copyStatus.textContent =
						"Could not copy automatically. Select the commands and copy them manually.";
				}
				return;
			}

			window.clearTimeout(copyReset);
			copyButton.textContent = "Copied";
			if (copyStatus) {
				copyStatus.textContent = "Commands copied to clipboard.";
			}
			copyReset = window.setTimeout(() => {
				copyButton.textContent = "Copy Commands";
				if (copyStatus) {
					copyStatus.textContent = "";
				}
			}, 2500);
		});
	}

	/* Sync initial state from the URL fragment and layout. */
	requestUpdate();
	if (window.location.hash) {
		setTimeout(requestUpdate, 0);
	}
})();

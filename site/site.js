// Extras only: the site reads the same without this file.
"use strict";

// Colours Mylo code. One pass, so a word inside a string or comment is left alone.
const TOKENS = /(\/\/[^\n]*|\/\*[\s\S]*?\*\/)|([bf]?"(?:\\.|[^"\\])*")|\b(fn|cfn|struct|enum|mod|import|native|ret|if|elif|else|for|in|forever|break|continue|region|clear|true|false|print|embed|module_path|monitor|debugger)\b/g;

function colour(code) {
    const text = code.textContent;
    const parts = [];
    let last = 0;
    for (const match of text.matchAll(TOKENS)) {
        const span = document.createElement("span");
        span.className = match[1] ? "comment" : match[2] ? "string" : "word";
        span.textContent = match[0];
        parts.push(text.slice(last, match.index), span);
        last = match.index + match[0].length;
    }
    code.replaceChildren(...parts, text.slice(last));
}

// A tutorial's blocks add up to one program, so copying a later block copies everything so far.
function program(pre) {
    let text = pre.querySelector("code").textContent;
    const all = [...document.querySelectorAll("pre.mylo")];
    for (let i = all.indexOf(pre); i > 0 && "add" in all[i].dataset; i--) {
        text = all[i - 1].querySelector("code").textContent + "\n" + text;
    }
    return text + "\n";
}

function addCopy(pre) {
    const button = document.createElement("button");
    const label = "add" in pre.dataset ? "Copy program so far" : "Copy";
    button.className = "copy";
    button.type = "button";
    button.textContent = label;
    button.addEventListener("click", async () => {
        try {
            await navigator.clipboard.writeText(program(pre));
            button.textContent = "Copied";
        } catch {
            button.textContent = "Couldn't copy";
        }
        setTimeout(() => { button.textContent = label; }, 1500);
    });
    pre.append(button);
}

for (const pre of document.querySelectorAll("pre.mylo, pre.sh")) {
    if (pre.classList.contains("mylo")) colour(pre.querySelector("code"));
    if (navigator.clipboard) addCopy(pre);
}

// Marks this page in the menu, which is the same HTML on every page.
const here = location.pathname.split("/").pop() || "index.html";
document.querySelector(`#menu a[href="${CSS.escape(here)}"]`)?.setAttribute("aria-current", "page");

// The standard library's search box.
const find = document.querySelector(".find");
if (find) {
    const groups = [...document.querySelectorAll("main section")];
    const none = document.querySelector(".none");
    find.hidden = false;
    find.addEventListener("input", () => {
        const wanted = find.value.trim().toLowerCase();
        let any = false;
        for (const group of groups) {
            let shown = false;
            for (const entry of group.querySelectorAll("article")) {
                const about = [...entry.querySelectorAll("h3, h3 + p")].map((e) => e.textContent).join(" ");
                entry.hidden = !about.toLowerCase().includes(wanted);
                if (!entry.hidden) shown = true;
            }
            group.hidden = !shown;
            any ||= shown;
        }
        none.hidden = any;
    });
}

// The download buttons go to the newest release's page. If GitHub answers, they go straight to its
// files instead.
const downloads = document.querySelectorAll("a[data-platform]");
if (downloads.length) {
    fetch("https://api.github.com/repos/bl1tmaps/mylo-lang/releases/latest")
        .then((answer) => answer.ok ? answer.json() : Promise.reject(answer.status))
        .then((release) => {
            for (const link of downloads) {
                const file = release.assets.find((a) => a.name.endsWith(`-${link.dataset.platform}.zip`));
                if (!file) continue;
                link.href = file.browser_download_url;
                link.title = `${file.name}, ${(file.size / 1e6).toFixed(1)} MB`;
            }
            const version = document.querySelector(".version");
            if (version) version.textContent = `The newest release is ${release.tag_name}, from ${new Date(release.published_at).toLocaleDateString(undefined, { dateStyle: "long" })}.`;
        })
        .catch(() => {});   // The links still work.
}

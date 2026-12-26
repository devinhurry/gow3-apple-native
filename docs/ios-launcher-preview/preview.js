// Static prototype. Values live only until the page reloads.
const pages = {
  display: [
    { name: "内部渲染", choices: ["720p", "540p", "432p", "360p", "动态"] },
    { name: "输出分辨率", choices: ["匹配屏幕", "宽 1280 px", "宽 960 px"] },
    { name: "帧率上限", choices: ["自动", "30 FPS"] },
    { name: "性能浮窗", initial: true },
  ],
  diagnostics: [
    { name: "性能诊断", description: "将渲染耗时等信息写入 log.txt" },
    { name: "掉音诊断", description: "记录音频队列状态" },
  ],
  resources: [
    { name: "游戏镜像", description: "完整版 · CUSA01740", file: "romfs.img" },
    { name: "图形包", description: "与当前构建匹配", file: "shaders.img" },
  ],
};

const home = document.querySelector("#home");
const settings = document.querySelector("#settings");
const options = document.querySelector("#options");
const reset = document.querySelector("#reset");
const notice = document.querySelector("#notice");
let timer;
function notify(message) {
  clearTimeout(timer);
  notice.textContent = message;
  notice.hidden = false;
  timer = setTimeout(() => notice.hidden = true, 2000);
}

function optionRow(item) {
  const row = document.createElement("div");
  row.className = "row";
  const label = document.createElement("div");
  label.textContent = item.name;
  if (item.description) {
    const small = document.createElement("small");
    small.textContent = item.description;
    label.append(small);
  }
  const value = document.createElement("div");
  value.className = "value";
  row.append(label, value);
  if (item.choices) {
    const result = document.createElement("output");
    result.textContent = item.choices[item.index ?? 0];
    function step(delta) {
      const button = document.createElement("button");
      button.innerHTML = '<span class="arrow"></span>';
      button.setAttribute("aria-label", item.name + (delta < 0 ? "上一项" : "下一项"));
      button.onclick = () => {
        const count = item.choices.length;
        item.index = ((item.index ?? 0) + count + delta) % count;
        result.textContent = item.choices[item.index];
      };
      return button;
    }
    value.append(step(-1), result, step(1));
  } else if (item.file) {
    value.textContent = item.file + "　✓";
  } else {
    const toggle = document.createElement("button");
    toggle.className = "switch";
    toggle.setAttribute("role", "switch");
    toggle.setAttribute("aria-label", item.name);
    function refresh() {
      const enabled = item.enabled ?? item.initial ?? false;
      toggle.setAttribute("aria-checked", String(enabled));
      toggle.textContent = enabled ? "开" : "关";
    }
    toggle.onclick = () => {
      item.enabled = toggle.getAttribute("aria-checked") !== "true";
      refresh();
    };
    refresh();
    value.append(toggle);
  }
  return row;
}

function openPage(page) {
  notice.hidden = true;
  home.hidden = true;
  settings.hidden = false;
  for (const button of settings.querySelectorAll("[data-open]")) {
    if (button.dataset.open === page) button.setAttribute("aria-current", "page");
    else button.removeAttribute("aria-current");
  }
  options.replaceChildren(...pages[page].map(optionRow));
  const resources = page === "resources";
  reset.hidden = resources;
  settings.querySelector("footer").textContent = resources
    ? "游戏镜像和图形包已就绪" : "更改将在下次启动游戏时生效";
  reset.onclick = () => {
    for (const item of pages[page]) {
      delete item.index;
      delete item.enabled;
    }
    openPage(page);
    notify("已恢复本页默认设置");
  };
}

function goBack() {
  notice.hidden = true;
  settings.hidden = true;
  home.hidden = false;
}

for (const button of document.querySelectorAll("[data-open]")) {
  button.onclick = () => openPage(button.dataset.open);
}
document.querySelector("#play").onclick = () => notify("界面预览 · 未连接游戏");
document.querySelector("#back").onclick = goBack;
document.addEventListener("keydown", event => {
  if (event.key === "Escape") goBack();
});

// Game art stays outside Git. Report missing local frames on a fresh checkout.
const artwork = location.hash === "#storm" ? ["menu.png"] : ["menu.png", "temples.png", "throne.png"];
for (const file of artwork) {
  const image = new Image();
  image.onerror = () => {
    home.hidden = true;
    notice.textContent = "缺少原版画面 " + file + "，请参照 README.md 准备素材";
    notice.hidden = false;
  };
  image.src = file;
}

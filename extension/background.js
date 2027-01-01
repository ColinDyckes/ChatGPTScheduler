// Edge/Chromium native sidebar; never open a tab or window.
function configure() {
  chrome.sidePanel.setPanelBehavior({openPanelOnActionClick:true}).catch(console.error);
}
chrome.runtime.onInstalled.addListener(configure);
chrome.runtime.onStartup.addListener(configure);
configure();

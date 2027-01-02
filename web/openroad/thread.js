// One of detailed routing's threads (omp.cpp), started before the program that will use it: a worker started by one that is busy waits until that is done
const openroadJs = new URLSearchParams(self.location.search).get('or') || '/engine/openroad/openroad.js';
importScripts(openroadJs);
// Once this script has ended: what is sent to a worker before then waits for the one that started it to hear of that, which is busy by then
setTimeout(() => postMessage('here'));

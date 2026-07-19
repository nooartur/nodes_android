#include "seed.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <cstring>
#include <vector>

#include "identity.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

void seed_log(const std::string& action, const std::string& detail)
{
	write_project_log(action, detail);
}

std::string trim(const std::string& value) {
	const char* ws = " \t\r\n";
	const size_t begin = value.find_first_not_of(ws);

	if (begin == std::string::npos) {
		return {};
	}

	const size_t end = value.find_last_not_of(ws);
	return value.substr(begin, end - begin + 1);
}

bool parse_endpoint(
	const std::string& value,
	std::string& ip,
	int& port
) {
	const size_t pos = value.rfind(':');

	if (pos == std::string::npos) {
		return false;
	}

	ip = value.substr(0, pos);
	const std::string port_text = value.substr(pos + 1);

	if (ip.empty() || port_text.empty()) {
		return false;
	}

	port = std::atoi(port_text.c_str());
	return port > 0;
}

bool same_bootstrap_node(
	const SeedBootstrapNode& left,
	const SeedBootstrapNode& right
) {
	return left.node_id == right.node_id;
}

void add_or_update_bootstrap_node(
	std::vector<SeedBootstrapNode>& nodes,
	const SeedBootstrapNode& node
) {
	if (node.node_id.empty() || node.ip.empty() || node.port <= 0) {
		return;
	}

	for (auto& existing : nodes) {
		if (same_bootstrap_node(existing, node)) {
			existing = node;
			return;
		}
	}

	nodes.push_back(node);
}

int seed_http_port(const SeedBootstrapNode& node) {
	return node.http_port > 0 ? node.http_port : 40227;
}

std::string seed_url_for(const SeedBootstrapNode& node) {
	if (!node.seed_url.empty()) {
		return node.seed_url;
	}

	return
		"http://" +
		node.ip +
		":" +
		std::to_string(seed_http_port(node)) +
		"/seed.html";
}

std::string bootstrap_json_url_for(const SeedBootstrapNode& node) {
	if (!node.bootstrap_json_url.empty()) {
		return node.bootstrap_json_url;
	}

	return
		"http://" +
		node.ip +
		":" +
		std::to_string(seed_http_port(node)) +
		"/bootstrap.json";
}

std::string json_escape(const std::string& value) {
	std::ostringstream out;

	for (unsigned char ch : value) {
		switch (ch) {
		case '"':
			out << "\\\"";
			break;
		case '\\':
			out << "\\\\";
			break;
		case '\b':
			out << "\\b";
			break;
		case '\f':
			out << "\\f";
			break;
		case '\n':
			out << "\\n";
			break;
		case '\r':
			out << "\\r";
			break;
		case '\t':
			out << "\\t";
			break;
		default:
			if (ch < 0x20) {
				const char* hex = "0123456789abcdef";
				out << "\\u00" << hex[(ch >> 4) & 0x0f] << hex[ch & 0x0f];
			}
			else {
				out << static_cast<char>(ch);
			}
			break;
		}
	}

	return out.str();
}

std::string build_bootstrap_json(
	const std::vector<SeedBootstrapNode>& bootstrap_nodes,
	const std::vector<SeedArtifact>& artifacts
) {
	std::ostringstream out;

	out << "{\n";
	out << "  \"network\": \"2p2\",\n";
	out << "  \"version\": \"1\",\n";
	out << "  \"bootstrap_nodes\": [\n";

	for (size_t i = 0; i < bootstrap_nodes.size(); ++i) {
		const auto& b = bootstrap_nodes[i];

		out << "    {\n";
		out << "      \"node_id\": \"" << json_escape(b.node_id) << "\",\n";
		out << "      \"ip\": \"" << json_escape(b.ip) << "\",\n";
		out << "      \"port\": " << b.port << ",\n";
		out << "      \"http_port\": " << seed_http_port(b) << ",\n";
		out << "      \"endpoint\": \"" << json_escape(b.ip) << ":" << b.port << "\",\n";
		out << "      \"seed_url\": \"" << json_escape(seed_url_for(b)) << "\",\n";
		out << "      \"bootstrap_json_url\": \"" << json_escape(bootstrap_json_url_for(b)) << "\"\n";
		out << "    }";

		if (i + 1 < bootstrap_nodes.size()) {
			out << ",";
		}

		out << "\n";
	}

	out << "  ],\n";
	out << "  \"artifacts\": [\n";

	for (size_t i = 0; i < artifacts.size(); ++i) {
		const auto& a = artifacts[i];

		out << "    {\n";
		out << "      \"os\": \"" << json_escape(a.os) << "\",\n";
		out << "      \"arch\": \"" << json_escape(a.arch) << "\",\n";
		out << "      \"name\": \"" << json_escape(a.name) << "\",\n";
		out << "      \"version\": \"" << json_escape(a.version) << "\",\n";
		out << "      \"hash\": \"" << json_escape(a.hash) << "\",\n";
		out << "      \"url\": \"" << json_escape(a.url) << "\",\n";
		out << "      \"size\": " << a.size << "\n";
		out << "    }";

		if (i + 1 < artifacts.size()) {
			out << ",";
		}

		out << "\n";
	}

	out << "  ]\n";
	out << "}\n";

	return out.str();
}

std::string build_bootstrap_dat(
	const std::vector<SeedBootstrapNode>& bootstrap_nodes
) {
	std::ostringstream out;

	for (const auto& node : bootstrap_nodes) {
		if (node.node_id.empty() || node.ip.empty() || node.port <= 0) {
			continue;
		}

		out
			<< node.node_id
			<< " "
			<< node.ip
			<< ":"
			<< node.port
			<< "\n";
	}

	return out.str();
}

std::string script_data_escape(const std::string& value) {
	std::string escaped;
	escaped.reserve(value.size());

	for (char ch : value) {
		switch (ch) {
		case '<':
			escaped += "\\u003c";
			break;
		case '>':
			escaped += "\\u003e";
			break;
		default:
			escaped += ch;
			break;
		}
	}

	return escaped;
}

std::string read_file_bytes(const std::string& path) {
	std::ifstream in(path, std::ios::binary);

	if (!in.good()) {
		return {};
	}

	std::ostringstream data;
	data << in.rdbuf();

	return data.str();
}

bool send_all_http(socket_t sock, const std::string& data) {
	size_t sent_total = 0;

	while (sent_total < data.size()) {
		int flags = 0;
#ifdef MSG_NOSIGNAL
		flags = MSG_NOSIGNAL;
#endif

		int sent = send(
			sock,
			data.data() + sent_total,
			static_cast<int>(data.size() - sent_total),
			flags);

		if (sent <= 0) {
			return false;
		}

		sent_total += static_cast<size_t>(sent);
	}

	return true;
}

std::string http_response(
	int code,
	const std::string& status,
	const std::string& content_type,
	const std::string& body
) {
	std::ostringstream out;

	out
		<< "HTTP/1.1 " << code << " " << status << "\r\n"
		<< "Content-Type: " << content_type << "\r\n"
		<< "Content-Length: " << body.size() << "\r\n"
		<< "Connection: close\r\n"
		<< "Access-Control-Allow-Origin: *\r\n"
		<< "\r\n"
		<< body;

	return out.str();
}

std::string http_download_response(
	const std::string& filename,
	const std::string& body
) {
	std::ostringstream out;

	out
		<< "HTTP/1.1 200 OK\r\n"
		<< "Content-Type: application/octet-stream\r\n"
		<< "Content-Length: " << body.size() << "\r\n"
		<< "Content-Disposition: attachment; filename=\"" << filename << "\"\r\n"
		<< "Connection: close\r\n"
		<< "Access-Control-Allow-Origin: *\r\n"
		<< "\r\n"
		<< body;

	return out.str();
}

std::string content_type_for(const std::string& path) {
	if (path == "bootstrap.json") {
		return "application/json; charset=utf-8";
	}

	return "text/html; charset=utf-8";
}

std::string path_for_route(const std::string& route) {
	if (route == "/" || route == "/seed.html") {
		return "seed.html";
	}

	if (route == "/bootstrap.json") {
		return "bootstrap.json";
	}

	return {};
}

std::string museum_hash_for_route(const std::string& route) {
	const std::string prefix = "/museum/";

	if (route.rfind(prefix, 0) != 0) {
		return {};
	}

	std::string hash = route.substr(prefix.size());
	const size_t query_pos = hash.find_first_of("?#");

	if (query_pos != std::string::npos) {
		hash = hash.substr(0, query_pos);
	}

	if (hash.empty() ||
		hash.find('/') != std::string::npos ||
		hash.find('\\') != std::string::npos) {
		return {};
	}

	return hash;
}

std::string route_without_query(const std::string& route) {
	const size_t pos = route.find_first_of("?#");

	if (pos == std::string::npos) {
		return route;
	}

	return route.substr(0, pos);
}

std::string artifact_name_for_hash(const std::string& hash) {
	std::ifstream in("artifacts.dat");
	std::string line;

	while (std::getline(in, line)) {
		std::stringstream ss(line);
		std::string old_hash;
		std::string name;

		ss >> old_hash >> name;

		if (old_hash == hash && !name.empty()) {
			return name;
		}
	}

	return hash;
}

} // namespace

SeedManager::SeedManager() {
}

SeedManager::~SeedManager() {
	disable_seed_mode();
}

bool SeedManager::enable_seed_mode() {
	// TODO:
	// 1. load bootstrap.dat
	// 2. load artifact.dat or museum index
	// 3. generate seed.html
	// 4. generate bootstrap.json
	// 5. start HTTP server
	// 6. print seed URL to console/log
	return false;
}

void SeedManager::disable_seed_mode() {
	if (!http_running_) {
		return;
	}

	http_running_ = false;
	wake_http_listener();

	if (http_socket_ != INVALID_SOCKET_FD) {
#ifdef _WIN32
		shutdown(http_socket_, SD_BOTH);
#else
		shutdown(http_socket_, SHUT_RDWR);
#endif
		CLOSE_SOCKET(http_socket_);
		http_socket_ = INVALID_SOCKET_FD;
	}

	if (http_thread_.joinable()) {
		http_thread_.detach();
	}
}

void SeedManager::wake_http_listener() {
	if (http_port_ == 0) {
		return;
	}

	socket_t sock = socket(AF_INET, SOCK_STREAM, 0);

	if (sock == INVALID_SOCKET_FD) {
		return;
	}

	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(http_port_);
	inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);

	connect(sock, (sockaddr*)&addr, sizeof(addr));
	CLOSE_SOCKET(sock);
}

std::vector<SeedBootstrapNode> SeedManager::load_bootstrap_nodes(const std::string& path) {
	std::vector<SeedBootstrapNode> nodes;
	std::ifstream in(path);

	if (!in.good()) {
		return nodes;
	}

	std::string line;

	while (std::getline(in, line)) {
		line = trim(line);

		if (line.empty() || line[0] == '#') {
			continue;
		}

		std::stringstream ss(line);

		SeedBootstrapNode node;
		std::string second;
		std::string third;
		std::string fourth;

		ss >> node.node_id >> second >> third >> fourth;

		if (node.node_id.empty() || second.empty()) {
			continue;
		}

		if (!third.empty() && second.find(':') == std::string::npos) {
			node.ip = second;
			node.port = std::atoi(third.c_str());

			if (!fourth.empty()) {
				node.http_port = std::atoi(fourth.c_str());
			}
		}
		else if (parse_endpoint(second, node.ip, node.port)) {
			if (!third.empty()) {
				node.http_port = std::atoi(third.c_str());
			}
		}
		else {
			continue;
		}

		if (node.ip.empty() || node.port <= 0) {
			continue;
		}

		if (node.http_port <= 0) {
			node.http_port = 40227;
		}

		auto existing = std::find_if(
			nodes.begin(),
			nodes.end(),
			[&node](const SeedBootstrapNode& old) {
				return same_bootstrap_node(old, node);
			});

		if (existing != nodes.end()) {
			*existing = node;
		}
		else {
			nodes.push_back(node);
		}
	}

	return nodes;
}

std::vector<SeedArtifact> SeedManager::load_artifacts(const std::string& path) {
	std::vector<SeedArtifact> artifacts;
	std::ifstream in(path);

	if (!in.good()) {
		return artifacts;
	}

	std::string line;

	while (std::getline(in, line)) {
		line = trim(line);

		if (line.empty() || line[0] == '#') {
			continue;
		}

		std::stringstream ss(line);

		SeedArtifact artifact;
		std::string timestamp;
		std::string source_node_id;
		std::string local_path;

		ss
			>> artifact.hash
			>> artifact.name
			>> artifact.size
			>> artifact.os
			>> artifact.arch
			>> timestamp
			>> source_node_id;

		std::getline(ss, local_path);
		local_path = trim(local_path);

		if (artifact.hash.empty() ||
			artifact.name.empty() ||
			artifact.os.empty() ||
			artifact.arch.empty()) {
			continue;
		}

		artifact.version = "0.1";

		if (local_path.rfind("http://", 0) == 0 ||
			local_path.rfind("https://", 0) == 0) {
			artifact.url = local_path;
		}
		else {
			artifact.url = "/museum/" + artifact.hash;
		}

		artifacts.push_back(artifact);
	}

	return artifacts;
}

std::string SeedManager::generate_seed_html_string(
	const std::vector<SeedBootstrapNode>& bootstrap_nodes,
	const std::vector<SeedArtifact>& artifacts
) {
	const std::string data = build_bootstrap_json(bootstrap_nodes, artifacts);

	std::ostringstream out;

	out << R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>2P2 Seed</title>
<style>
:root{color-scheme:light dark;font-family:Arial,sans-serif;}
body{margin:0;padding:24px;line-height:1.45;background:#f6f7f9;color:#1f2328;}
main{max-width:920px;margin:0 auto;}
section{margin:16px 0;padding:16px;border:1px solid #d0d7de;background:#fff;border-radius:8px;}
h1{font-size:28px;margin:0 0 16px;}h2{font-size:18px;margin:0 0 10px;}
code,pre{font-family:Consolas,monospace;}pre{overflow:auto;white-space:pre-wrap;}
a.button,button.button{display:inline-block;padding:10px 14px;background:#0969da;color:#fff;text-decoration:none;border:0;border-radius:6px;cursor:pointer;}
button.button:disabled{background:#8c959f;color:#fff;}
.muted{color:#57606a;}.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:12px;}
.actions{display:flex;gap:10px;align-items:center;flex-wrap:wrap;}
.artifact{border-top:1px solid #d0d7de;padding:12px 0;}.artifact:first-child{border-top:0;padding-top:0;}
.kv{display:grid;grid-template-columns:90px 1fr;gap:4px 10px;margin:8px 0;}
@media (prefers-color-scheme:dark){body{background:#0d1117;color:#e6edf3;}section{background:#161b22;border-color:#30363d}.artifact{border-color:#30363d}.muted{color:#8b949e}}
</style>
</head>
<body>
<main>
<h1>2P2 Seed</h1>
<section><h2>Bootstrap contacts</h2><div class="actions">
<button class="button" id="bootstrap-download" type="button">Download bootstrap.dat</button>
<span id="bootstrap-status" class="muted">Automatic download starts in 8 seconds.</span>
</div></section>
<section><h2>This device</h2><div class="grid">
<div>OS: <code id="os">detecting</code></div>
<div>Architecture: <code id="arch">detecting</code></div>
</div></section>
<section><h2>Search</h2><div id="status" class="muted">Preparing bootstrap scan...</div></section>
<section><h2>Recommended binary</h2><div id="candidate" class="muted">Searching...</div></section>
<section><h2>All artifacts</h2><div id="all-artifacts" class="muted">Waiting for bootstrap responses...</div></section>
<section><h2>Bootstrap nodes</h2><pre id="bootstrap"></pre></section>
<section><h2>Seed data</h2><pre id="raw"></pre></section>
</main>
<script id="seed-data" type="application/json">
)HTML";
	out << script_data_escape(data);
	out << R"HTML(
</script>
<script>
const seedData=JSON.parse(document.getElementById('seed-data').textContent);
const timeoutMs=2500;
let autoDownloadTimer=null;
let autoDownloadHash='';
let bootstrapAutoTimer=null;

function detectOS(){
  const ua=navigator.userAgent.toLowerCase();
  const p=(navigator.platform||'').toLowerCase();
  const vendor=(navigator.vendor||'').toLowerCase();
  if(/android/.test(ua))return 'android';
  if(/win/.test(p)||/windows/.test(ua))return 'windows';
  if(/linux/.test(p)||/linux/.test(ua))return 'linux';
  if(/mac/.test(p)||/macintosh|mac os/.test(ua)||/apple/.test(vendor))return 'macos';
  return 'unknown';
}

function detectArch(){
  const ua=navigator.userAgent.toLowerCase();
  const p=(navigator.platform||'').toLowerCase();
  const uaData=(navigator.userAgentData&&navigator.userAgentData.platform?String(navigator.userAgentData.platform).toLowerCase():'');
  const s=ua+' '+p+' '+uaData;
  if(/arm64|aarch64/.test(s))return 'arm64';
  if(/armv7|armv6| arm|linux arm/.test(s))return 'arm';
  if(/wow64|win64|x86_64|x64|amd64/.test(s))return 'x64';
  if(/i686|i386|x86/.test(s))return 'x86';
  return 'unknown';
}

function endpoint(node){
  return node.endpoint||`${node.ip||'unknown'}:${node.port||0}`;
}

function bootstrapDatText(){
  return (seedData.bootstrap_nodes||[])
    .filter(node=>node.node_id&&node.ip&&node.port)
    .map(node=>`${node.node_id} ${node.ip}:${node.port}`)
    .join('\n')+'\n';
}

function bootstrapDatUrl(){
  if(location.protocol==='http:'||location.protocol==='https:'){
    return `/bootstrap.dat?t=${Date.now()}`;
  }
  const blob=new Blob([bootstrapDatText()],{type:'text/plain;charset=utf-8'});
  return URL.createObjectURL(blob);
}

function downloadBootstrapDat(manual=false){
  const link=document.createElement('a');
  const url=bootstrapDatUrl();
  link.href=url;
  link.download='bootstrap.dat';
  link.style.display='none';
  document.body.appendChild(link);
  link.click();
  link.remove();
  if(url.startsWith('blob:'))setTimeout(()=>URL.revokeObjectURL(url),1000);
  document.getElementById('bootstrap-status').textContent=
    manual?'bootstrap.dat download started.':'bootstrap.dat automatic download started.';
}

function scheduleBootstrapDatDownload(){
  if(bootstrapAutoTimer)clearTimeout(bootstrapAutoTimer);
  bootstrapAutoTimer=setTimeout(()=>downloadBootstrapDat(false),8000);
}

function bootstrapUrls(node){
  const urls=[];
  if(node.bootstrap_json_url)urls.push(node.bootstrap_json_url);
  if(node.ip&&node.http_port)urls.push(`http://${node.ip}:${node.http_port}/bootstrap.json`);
  if(node.ip)urls.push(`http://${node.ip}:40227/bootstrap.json`);
  return [...new Set(urls)];
}

function resolveArtifactUrl(url, source){
  if(!url)return '';
  try{
    if(/^https?:\/\//i.test(url))return url;
    if(source&&/^https?:\/\//i.test(source))return new URL(url,source).href;
    return url;
  }catch(e){
    return url;
  }
}

function normalizeArtifact(artifact, source){
  return {
    os: artifact.os||artifact.platform||'unknown',
    arch: artifact.arch||artifact.architecture||'unknown',
    name: artifact.name||'unnamed',
    version: artifact.version||'unknown',
    hash: artifact.hash||'',
    size: Number(artifact.size||0),
    url: resolveArtifactUrl(artifact.url||artifact.download_url||'',source),
    source: source||'embedded'
  };
}

function formatSize(bytes){
  if(!bytes)return 'unknown';
  const units=['B','KB','MB','GB'];
  let size=bytes;
  let unit=0;
  while(size>=1024&&unit<units.length-1){size/=1024;unit++;}
  return `${size.toFixed(unit?1:0)} ${units[unit]}`;
}

function artifactNode(artifact){
  const root=document.createElement('div');
  root.className='artifact';
  const title=document.createElement('div');
  title.innerHTML=`<strong>${artifact.name}</strong> <span class="muted">${artifact.os}/${artifact.arch}</span>`;
  root.appendChild(title);
  const kv=document.createElement('div');
  kv.className='kv';
  kv.innerHTML=
    `<span class="muted">Version</span><code>${artifact.version}</code>`+
    `<span class="muted">Size</span><code>${formatSize(artifact.size)}</code>`+
    `<span class="muted">Hash</span><code>${artifact.hash||'unknown'}</code>`+
    `<span class="muted">Source</span><code>${artifact.source}</code>`;
  root.appendChild(kv);
  if(artifact.url){
    const link=document.createElement('a');
    link.className='button';
    link.href=artifact.url;
    link.download=artifact.name||artifact.hash||'2p2-binary';
    link.textContent='Download';
    root.appendChild(link);
  }else{
    const button=document.createElement('button');
    button.className='button';
    button.disabled=true;
    button.textContent='Download';
    root.appendChild(button);
  }
  return root;
}

function scheduleAutoDownload(artifact){
  if(autoDownloadTimer){
    clearTimeout(autoDownloadTimer);
    autoDownloadTimer=null;
  }
  autoDownloadHash='';
  if(!artifact||!artifact.url)return;
  autoDownloadHash=artifact.hash||artifact.url;
  autoDownloadTimer=setTimeout(()=>{
    if(autoDownloadHash!==(artifact.hash||artifact.url))return;
    const link=document.createElement('a');
    link.href=artifact.url;
    link.download=artifact.name||artifact.hash||'2p2-binary';
    link.style.display='none';
    document.body.appendChild(link);
    link.click();
    link.remove();
  },10000);
}

function renderCandidate(artifact, autoDownload=false){
  const box=document.getElementById('candidate');
  box.textContent='';
  if(!artifact){
    if(autoDownload)scheduleAutoDownload(null);
    box.className='muted';
    box.textContent='No exact binary match found.';
    return;
  }
  box.className='';
  box.appendChild(artifactNode(artifact));
  if(autoDownload)scheduleAutoDownload(artifact);
}

function renderAll(artifacts){
  const box=document.getElementById('all-artifacts');
  box.textContent='';
  if(!artifacts.length){
    box.className='muted';
    box.textContent='No artifacts found in embedded data or bootstrap responses.';
    return;
  }
  box.className='';
  artifacts.forEach(a=>box.appendChild(artifactNode(a)));
}

function fetchJsonWithTimeout(url, ms){
  const controller=new AbortController();
  const timer=setTimeout(()=>controller.abort(),ms);
  return fetch(url,{cache:'no-store',signal:controller.signal})
    .then(response=>{
      if(!response.ok)throw new Error(`HTTP ${response.status}`);
      return response.json();
    })
    .finally(()=>clearTimeout(timer));
}

async function scanBootstraps(nodes){
  const status=document.getElementById('status');
  const allArtifacts=(seedData.artifacts||[]).map(a=>normalizeArtifact(a,'embedded'));
  let best=allArtifacts.find(a=>a.os===detectedOS&&a.arch===detectedArch)||null;

  for(const node of nodes){
    const urls=bootstrapUrls(node);
    let loaded=false;
    status.textContent=`Polling ${endpoint(node)}...`;

    for(const url of urls){
      try{
        const data=await fetchJsonWithTimeout(url,timeoutMs);
        const remoteArtifacts=(data.artifacts||[]).map(a=>normalizeArtifact(a,url));
        allArtifacts.push(...remoteArtifacts);
        if(!best){
          best=remoteArtifacts.find(a=>a.os===detectedOS&&a.arch===detectedArch)||null;
          if(best)renderCandidate(best);
        }
        loaded=true;
        break;
      }catch(e){
        console.warn('bootstrap fetch failed',url,e);
      }
    }

    if(!loaded){
      console.warn('bootstrap unavailable',node);
    }
  }

  if(!best){
    best=allArtifacts.find(a=>a.os===detectedOS&&a.arch===detectedArch)||null;
  }

  status.textContent=`Search complete. Artifacts found: ${allArtifacts.length}.`;
  renderCandidate(best,true);
  renderAll(allArtifacts);
}

const detectedOS=detectOS();
const detectedArch=detectArch();
document.getElementById('os').textContent=detectedOS;
document.getElementById('arch').textContent=detectedArch;
document.getElementById('bootstrap-download').addEventListener('click',()=>downloadBootstrapDat(true));
scheduleBootstrapDatDownload();

const nodes=seedData.bootstrap_nodes||[];
document.getElementById('bootstrap').textContent=
  nodes.map(n=>`${n.node_id} p2p=${endpoint(n)} http=${n.http_port||40227}`).join('\n')||
  'No bootstrap nodes found';
document.getElementById('raw').textContent=JSON.stringify(seedData,null,2);

renderCandidate((seedData.artifacts||[]).map(a=>normalizeArtifact(a,'embedded')).find(a=>a.os===detectedOS&&a.arch===detectedArch)||null);
scanBootstraps(nodes);
</script>
</body>
</html>
)HTML";

	return out.str();
}

bool SeedManager::generate_seed_html(
	const std::string& output_path,
	const std::vector<SeedBootstrapNode>& bootstrap_nodes,
	const std::vector<SeedArtifact>& artifacts
) {
	return write_file_if_changed(
		output_path,
		generate_seed_html_string(bootstrap_nodes, artifacts));
}

std::string SeedManager::generate_bootstrap_json_string(
	const std::vector<SeedBootstrapNode>& bootstrap_nodes,
	const std::vector<SeedArtifact>& artifacts
) {
	return build_bootstrap_json(bootstrap_nodes, artifacts);
}

bool SeedManager::generate_bootstrap_json(
	const std::string& output_path,
	const std::vector<SeedBootstrapNode>& bootstrap_nodes,
	const std::vector<SeedArtifact>& artifacts
) {
	return write_file_if_changed(
		output_path,
		generate_bootstrap_json_string(bootstrap_nodes, artifacts));
}

bool SeedManager::write_file_if_changed(
	const std::string& path,
	const std::string& content
) {
	const std::filesystem::path target(path);
	const std::filesystem::path tmp =
		target.string() + ".tmp";

	{
		std::ofstream out(tmp, std::ios::binary | std::ios::trunc);

		if (!out.good()) {
			seed_log("SEED_ERROR", target.filename().string() + " write_failed");
			return false;
		}

		out << content;

		if (!out.good()) {
			seed_log("SEED_ERROR", target.filename().string() + " write_failed");
			return false;
		}
	}

	std::error_code ec;
	const bool exists =
		std::filesystem::exists(target, ec);

	if (exists && read_file_bytes(path) == content) {
		std::filesystem::remove(tmp, ec);
		seed_log("SEED_FILE", target.filename().string() + " unchanged");
		return true;
	}

#ifdef _WIN32
	if (!MoveFileExA(
		tmp.string().c_str(),
		target.string().c_str(),
		MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
		std::filesystem::remove(tmp, ec);
		seed_log("SEED_ERROR", target.filename().string() + " update_failed");
		return false;
	}
#else
	std::filesystem::rename(tmp, target, ec);

	if (ec) {
		std::filesystem::remove(tmp, ec);
		seed_log("SEED_ERROR", target.filename().string() + " update_failed");
		return false;
	}
#endif

	seed_log("SEED_FILE", target.filename().string() + " updated");
	return true;
}

bool SeedManager::start_http_server(const std::string& bind_ip, int port) {
	if (http_running_) {
		return true;
	}

	http_socket_ = socket(AF_INET, SOCK_STREAM, 0);

	if (http_socket_ == INVALID_SOCKET_FD) {
		return false;
	}

	int reuse = 1;
	setsockopt(
		http_socket_,
		SOL_SOCKET,
		SO_REUSEADDR,
		reinterpret_cast<const char*>(&reuse),
		sizeof(reuse));

	sockaddr_in addr;
	std::memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_port = htons(static_cast<uint16_t>(port));

	if (inet_pton(AF_INET, bind_ip.c_str(), &addr.sin_addr) != 1) {
		CLOSE_SOCKET(http_socket_);
		http_socket_ = INVALID_SOCKET_FD;
		return false;
	}

	if (bind(http_socket_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0) {
		CLOSE_SOCKET(http_socket_);
		http_socket_ = INVALID_SOCKET_FD;
		return false;
	}

	if (listen(http_socket_, 16) < 0) {
		CLOSE_SOCKET(http_socket_);
		http_socket_ = INVALID_SOCKET_FD;
		return false;
	}

	http_running_ = true;
	http_port_ = port;
	seed_url_ = "http://" + bind_ip + ":" + std::to_string(port) + "/";
	http_thread_ = std::thread(&SeedManager::http_server_loop, this);

	return true;
}

void SeedManager::http_server_loop() {
	while (http_running_) {
		sockaddr_in client_addr;
#ifdef _WIN32
		int client_len = sizeof(client_addr);
#else
		socklen_t client_len = sizeof(client_addr);
#endif

		socket_t client =
			accept(
				http_socket_,
				reinterpret_cast<sockaddr*>(&client_addr),
				&client_len);

		if (client == INVALID_SOCKET_FD) {
			if (http_running_) {
				continue;
			}

			break;
		}

		char buffer[4096] = {};
		int received =
			recv(client, buffer, sizeof(buffer) - 1, 0);

		if (received <= 0) {
			CLOSE_SOCKET(client);
			continue;
		}

		std::stringstream request(buffer);
		std::string method;
		std::string route;
		std::string version;

		request >> method >> route >> version;

		std::string response;
		const std::string clean_route = route_without_query(route);

		if (method != "GET") {
			response =
				http_response(
					405,
					"Method Not Allowed",
					"text/plain; charset=utf-8",
					"Method Not Allowed\n");
		}
		else if (clean_route == "/bootstrap.dat") {
			const std::string body = build_runtime_bootstrap_dat();

			if (body.empty()) {
				response =
					http_response(
						404,
						"Not Found",
						"text/plain; charset=utf-8",
						"Not Found\n");
			}
			else {
				response =
					http_download_response(
						"bootstrap.dat",
						body);
			}
		}
		else {
			const std::string museum_hash =
				museum_hash_for_route(route);

			if (!museum_hash.empty()) {
				if (!artifact_distribution_allowed()) {
					response =
						http_response(
							403,
							"Forbidden",
							"text/plain; charset=utf-8",
							"Artifact distribution is available through bootstrap nodes only.\n");
					send_all_http(client, response);
					CLOSE_SOCKET(client);
					continue;
				}

				const std::string file_path =
					(std::filesystem::path("museum") / museum_hash).string();
				const std::string body =
					read_file_bytes(file_path);

				if (body.empty()) {
					response =
						http_response(
							404,
							"Not Found",
							"text/plain; charset=utf-8",
							"Not Found\n");
				}
				else {
					response =
						http_download_response(
							artifact_name_for_hash(museum_hash),
							body);
				}
			}
			else {
				const std::string file_path =
					path_for_route(route);

				if (file_path.empty()) {
					response =
						http_response(
							404,
							"Not Found",
							"text/plain; charset=utf-8",
							"Not Found\n");
				}
				else {
					const std::string body =
						read_file_bytes(file_path);

					if (body.empty()) {
						response =
							http_response(
								404,
								"Not Found",
								"text/plain; charset=utf-8",
								"Not Found\n");
					}
					else {
						response =
							http_response(
								200,
								"OK",
								content_type_for(file_path),
								body);
					}
				}
			}
		}

		send_all_http(client, response);
		CLOSE_SOCKET(client);
	}
}

std::string SeedManager::get_seed_url() const {
	return seed_url_;
}

void SeedManager::use_self_seed_url() {
	seed_url_ = has_self_node_ ? seed_url_for(self_node_) : std::string{};
}

bool SeedManager::use_bootstrap_seed_url(
	const std::vector<SeedBootstrapNode>& nodes
) {
	seed_url_.clear();
	for (const auto& node : nodes) {
		if (node.node_id.empty() ||
			node.ip.empty() ||
			node.port <= 0 ||
			(has_self_node_ && node.node_id == self_node_.node_id)) {
			continue;
		}

		seed_url_ = seed_url_for(node);
		return true;
	}

	return false;
}

void SeedManager::set_distribution_guard(std::function<bool()> guard) {
	distribution_guard_ = guard;
}

bool SeedManager::artifact_distribution_allowed() const {
	return !distribution_guard_ || distribution_guard_();
}

std::string SeedManager::get_seed_file_path() const {
	return seed_file_path;
}

void SeedManager::set_self_node(
	const std::string& node_id,
	const std::string& ip,
	int port,
	int http_port
) {
	self_node_.node_id = node_id;
	self_node_.ip = ip;
	self_node_.port = port;
	self_node_.http_port = http_port > 0 ? http_port : 40227;
	self_node_.seed_url = seed_url_for(self_node_);
	self_node_.bootstrap_json_url = bootstrap_json_url_for(self_node_);
	has_self_node_ =
		!self_node_.node_id.empty() &&
		!self_node_.ip.empty() &&
		self_node_.port > 0;
}

std::string SeedManager::build_runtime_bootstrap_dat() {
	auto nodes = load_bootstrap_nodes("bootstrap.dat");

	if (has_self_node_ && artifact_distribution_allowed()) {
		add_or_update_bootstrap_node(nodes, self_node_);
	}

	return build_bootstrap_dat(nodes);
}

bool SeedManager::broadcast_seed_url() {
	// TODO:
	// UDP broadcast to local network:
	// 2P2_SEED_AVAILABLE <seed_url_>
	return false;
}

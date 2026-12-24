/* The phone page of ov_upload.c. One source for both languages: each visible text is T("Italian", "English").
 * No apostrophe inside a text: it would end the quoted attribute or JavaScript string around it.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#define OV_PAGE(T) \
    "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'>" \
    "<title>OpenVelo</title><body style='font:18px sans-serif;margin:24px'><h2>" T("Le tue corse", "Your rides") "</h2>" \
    "<p>" T("Tocca una corsa per scaricare il file .fit.", "Tap a ride to download the .fit file.") "</p><div id=r>...</div><hr><h2>" \
    T("Invia percorsi", "Send routes") "</h2><p>" \
    T("Puoi scegliere pi&ugrave; file insieme.", "You can choose several files together.") "</p>" \
    "<input type=file id=f accept='.gpx' multiple><p><button id=b style='font:18px sans-serif;padding:10px 24px'>" T("Invia", "Send") "</button>" \
    "<p id=m style='white-space:pre-line'></p><hr><h2>" T("Invia una mappa", "Send a map") "</h2><p>" \
    T("File .map, .ovroads o .ovtowns. Riavvia il dispositivo dopo l'invio.", "A .map, .ovroads or .ovtowns file. Restart the device after sending.") "</p>" \
    "<input type=file id=g accept='.map,.ovroads,.ovtowns'><p><button id=h style='font:18px sans-serif;padding:10px 24px'>" \
    T("Invia la mappa", "Send the map") "</button>" \
    "<p id=q></p><hr><h2>" T("Nomi", "Names") "</h2><p>" T("Lascia vuoto per non cambiare.", "Leave empty to keep the current one.") "</p>" \
    "<p>" T("Il tuo nome", "Your name") "<br><input id=n maxlength=23 style='font:18px sans-serif;width:90%'></p>" \
    "<div id=k></div><p><button id=c style='font:18px sans-serif;padding:10px 24px'>" T("Salva i nomi", "Save the names") "</button><p id=o></p>" \
    "<hr><h2>" T("Rete Wi-Fi", "Wi-Fi network") "</h2><p>" \
    T("Per aggiornare ora e GPS da casa. Il dispositivo la ricorda.", "To update time and GPS at home. The device remembers it.") "</p>" \
    "<p>" T("Nome della rete", "Network name") "<br><input id=s maxlength=32 style='font:18px sans-serif;width:90%'></p>" \
    "<p>Password<br><input id=w maxlength=64 style='font:18px sans-serif;width:90%'></p>" \
    "<p><button id=d style='font:18px sans-serif;padding:10px 24px'>" T("Salva la rete", "Save the network") "</button><p id=e></p>" \
    "<script>function field(t,id){k.insertAdjacentHTML('beforeend','<p>'+t+'<br><input id='+id+' maxlength=23 style=\"font:18px sans-serif;width:90%\"></p>')}" \
    "for(let i=0;i<6;i++)field('" T("Bici", "Bike") " '+(i+1),'b'+i);for(let i=0;i<8;i++)field('" T("Attivit&agrave;", "Activity") " '+(i+1),'a'+i);" \
    "async function send(url,body,out){out.textContent='" T("Invio...", "Sending...") "';try{const r=await fetch(url,{method:'POST',body});" \
    "out.textContent=await r.text()}catch(x){out.textContent='" T("Invio non riuscito", "Sending failed") "'}}" \
    "b.onclick=async()=>{const l=[...f.files],z=l.length;let y=0,v='';if(!z){m.textContent='" T("Scegli un file GPX", "Choose a GPX file") "';return}" \
    "b.disabled=true;for(let i=0;i<z;i++){m.textContent='" T("Invio", "Sending") " '+(i+1)+'/'+z+'...';let u='" T("Invio non riuscito", "Sending failed") "';" \
    "try{const r=await fetch('/upload?t='+Math.floor(Date.now()/1000)+'&i='+(i+1)+'&n='+z+'&name='+encodeURIComponent(l[i].name),{method:'POST',body:l[i]});" \
    "u=await r.text();if(r.ok){y++;if(z>1)continue}}catch(x){}v+=(z>1?l[i].name+': ':'')+u+'\\n'}" \
    "m.textContent=(z>1?'" T("Percorsi ricevuti", "Routes received") ": '+y+'/'+z+'\\n':'')+v;b.disabled=false};" \
    "h.onclick=()=>{const x=g.files[0];if(!x){q.textContent='" T("Scegli un file", "Choose a file") "';return}" \
    "send('/map?name='+encodeURIComponent(x.name),x,q)};" \
    "c.onclick=()=>{const p=new URLSearchParams();if(n.value)p.set('name',n.value);" \
    "for(const x of k.querySelectorAll('input'))if(x.value)p.set(x.id,x.value);send('/profile',p.toString(),o)};" \
    "d.onclick=()=>{const p=new URLSearchParams();p.set('ssid',s.value);p.set('pass',w.value);send('/wifi',p.toString(),e)};" \
    "fetch('/rides').then(x=>x.text()).then(t=>{r.innerHTML=t||'" T("Nessuna corsa", "No rides") "'}).catch(()=>{r.textContent='" \
    T("Elenco non disponibile", "List not available") "'})</script>"

#define OV_PAGE_IT(it, en) it
#define OV_PAGE_EN(it, en) en
static const char k_page_it[] = OV_PAGE(OV_PAGE_IT);
static const char k_page_en[] = OV_PAGE(OV_PAGE_EN);

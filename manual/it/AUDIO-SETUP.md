# Configurazione audio: cosa collegare

Practice Vibes ascolta il tuo strumento: per tenere il diario di studio, accordare, fare loop e registrare. Quello che
colleghi fa la differenza tra "funziona e basta" e "devo continuare a premere Avvia".

---

## La scelta migliore: un'interfaccia audio (scheda audio)

Una piccola **interfaccia audio** USB con un ingresso per strumento (spesso chiamato Hi-Z o "Inst"). Chitarra o basso
direttamente lì, cuffie nella sua presa cuffie. Su iPad usane una compatibile con iPad (USB-C, o un adattatore tipo
iRig).

Perché è la migliore:
- **Il diario di studio è completamente automatico.** L'app sente solo il tuo strumento, quindi conta esattamente i
  minuti in cui suoni e si ferma quando smetti.
- **Poco ritardo** tra quando suoni e quando ti senti (il capitolo 2 spiega come ridurlo).
- Suono pulito per i plugin di effetti, i loop e i take.

Tastiere: l'uscita line o cuffie della tastiera in un ingresso line. Cantanti: un microfono nell'ingresso mic
dell'interfaccia (un microfono vicino sente molto meno la stanza di uno integrato).

**Su Windows**, installa il driver **ASIO** dell'interfaccia dal sito del produttore, se c'è, e scegli **ASIO** nelle
Impostazioni audio: dà il ritardo più basso.

**Su Linux**, le interfacce USB class compliant funzionano senza driver. Nelle Impostazioni audio, **JACK** dà il
ritardo più basso (sui desktop attuali installa `pipewire-jack`; condivide l'interfaccia con le altre app). Funziona
anche **ALSA**: il dispositivo "default" o "pipewire" suona insieme alle altre app, mentre il dispositivo "hw:"
dell'interfaccia dà meno ritardo ma tiene l'interfaccia solo per Practice Vibes.

---

## Una tastiera MIDI conta come suonare

Collega una tastiera MIDI (USB o Bluetooth MIDI) e **le note che suoni contano come tempo di studio**, come il suono
su un ingresso audio. Non serve un ingresso audio. Per sentire la tastiera attraverso l'app, aggiungi un plugin
strumento nel Rig (capitolo 10); oppure ascolta gli altoparlanti della tastiera.

Se anche altri dispositivi MIDI mandano note (un pad, un sequencer), scegli quello che conta: **Impostazioni audio** ›
**Note MIDI** › **Solo da**. Le pressioni di un footswitch non contano mai.

---

## Sconsigliato: il microfono integrato del dispositivo

Il microfono di un iPad o di un portatile sente tutta la stanza: voci, TV, strada. Se l'app contasse anche quello, il
diario si riempirebbe di rumore. Per questo con un microfono l'app non conta da sola: tocchi **Avvia** e **Pausa**
nella scheda Oggi (dopo 10 minuti di silenzio va in pausa da sola).

Va bene per provare l'app, per l'accordatore e per uno strumento acustico in una stanza silenziosa. Ma per
l'esperienza "suoni e basta" usa un'interfaccia o una tastiera MIDI.

L'app indovina che tipo di ingresso hai. Puoi cambiarlo per ogni ingresso in **Impostazioni audio** › **Diario di
studio**.

---

## Cuffie

Usa cuffie **con il filo**. Le **cuffie Bluetooth** aggiungono un ritardo (spesso 150 ms o più) che nessuna
impostazione può togliere: vanno bene per ascoltare i brani, non per sentirti mentre suoni.

Se ascolti il tuo strumento attraverso l'app dagli altoparlanti mentre l'ingresso è un microfono, c'è il larsen (un
fischio forte). Per questo l'app parte sempre con lo strumento silenziato: attiva **Rig** › **Monitor ingresso (usa le
cuffie!)** quando hai le cuffie.

---

## Poi

- Impostazioni, dimensione del buffer e monitor, passo per passo: capitolo **2. Prima configurazione** della guida.
- Come il diario conta il tuo tempo: capitolo **3. Oggi**.

// Text the recomp adds in French, German, Italian, Spanish and Indonesian: Double Agent recomp's wording where the
// English is the same, in sentence case with German's nouns capitalized; the panel's rows and the game's menu show it
// in capitals. Indonesian has no game strings on any disc, so only this text changes with it.
#include <algorithm>
#include <cctype>
#include <iterator>
#include <map>
#include <mutex>

#include "common/options.h"
#include "common/translations.h"

namespace {

// in game::kLanguages order after int; an empty one (the touch rows the other languages lack) stays English
struct Entry {
    std::string_view english;
    std::u16string_view text[5];
};
constexpr Entry kEntries[] = {
    // the settings pages and their sections
    {"GENERAL", {u"Général", u"Allgemein", u"Generale", u"General", u"Umum"}},
    {"DISPLAY", {u"Affichage", u"Anzeige", u"Video", u"Pantalla", u"Tampilan"}},
    {"GRAPHICS", {u"Graphismes", u"Grafik", u"Grafica", u"Gráficos", u"Grafis"}},
    {"PRESS A KEY", {u"Appuyez sur une touche", u"Taste drücken", u"Premi un tasto", u"Pulsa una tecla", u"Tekan tombol"}},
    {"UNBOUND", {u"Non assigné", u"Nicht belegt", u"Non assegnato", u"Sin asignar", u"Belum diatur"}},
    {"TOUCH", {{}, {}, {}, {}, u"Sentuh"}},
    {"TOUCH TO CONTINUE", {u"Touchez pour continuer", u"Zum Fortfahren berühren", u"Tocca per continuare", u"Toca para continuar", u"Sentuh untuk melanjutkan"}},
    {"DRAG TO MOVE, PINCH OR - + TO RESIZE", {{}, {}, {}, {}, u"Seret untuk memindah, cubit atau - + untuk mengubah ukuran"}},
    {"PERFORMANCE", {u"Performances", u"Leistung", u"Prestazioni", u"Rendimiento", u"Performa"}},
    {"TOUCH CONTROLS", {u"Commandes tactiles", u"Touch-Steuerung", u"Comandi touch", u"Controles táctiles", u"Kontrol sentuh"}},
    {"UPDATES", {u"Mises à jour", u"Updates", u"Aggiornamenti", u"Actualizaciones", u"Pembaruan"}},
    {"CONTROLS", {{}, {}, {}, {}, u"Kontrol"}},

    // the settings rows
    {"RESOLUTION", {u"Résolution", u"Auflösung", u"Risoluzione", u"Resolución", u"Resolusi"}},
    {"RENDER RESOLUTION", {u"Résolution de rendu", u"Render-Auflösung", u"Risoluzione di rendering", u"Resolución de renderizado", u"Resolusi render"}},
    {"VERTICAL SYNC", {u"Synchro verticale", u"V-Sync", u"Sincronia verticale", u"Sincronismo vertical", u"Sinkronisasi vertikal"}},
    {"MAX FRAME RATE", {u"Images par seconde max.", u"Max. Bildrate", u"Frame rate massimo", u"Fotogramas por segundo máx.", u"Frame rate maks."}},
    {"ASPECT RATIO", {{}, {}, {}, {}, u"Rasio aspek"}},
    {"GAME RESOLUTION", {{}, {}, {}, {}, u"Resolusi game"}},
    {"INTERFACE WIDTH", {{}, {}, {}, {}, u"Lebar antarmuka"}},
    {"GAME FPS", {{}, {}, {}, {}, u"FPS game"}},
    {"GRAPHICS QUALITY", {{}, {}, {}, {}, u"Kualitas grafis"}},
    {"CUSTOM", {{}, {}, {}, {}, u"Kustom"}},
    {"BLOOM", {{}, {}, {}, {}, u"Bloom"}},
    {"SHADOWS", {{}, {}, {}, {}, u"Bayangan"}},
    {"REFLECTIONS", {{}, {}, {}, {}, u"Pantulan"}},
    {"WATER DROPS", {{}, {}, {}, {}, u"Tetes air"}},
    {"EFFECT DETAIL", {{}, {}, {}, {}, u"Detail efek"}},
    {"TEXTURE DETAIL", {{}, {}, {}, {}, u"Detail tekstur"}},
    {"TEXTURE COLOR", {{}, {}, {}, {}, u"Warna tekstur"}},
    {"ANISOTROPIC FILTER", {{}, {}, {}, {}, u"Filter anisotropik"}},
    {"ANTI-ALIASING", {{}, {}, {}, {}, u"Anti-aliasing"}},
    {"LOWER", {{}, {}, {}, {}, u"Lebih rendah"}},
    {"LOW", {{}, {}, {}, {}, u"Rendah"}},
    {"MEDIUM", {{}, {}, {}, {}, u"Sedang"}},
    {"HIGH", {{}, {}, {}, {}, u"Tinggi"}},
    {"COLOR STYLE", {{}, {}, {}, {}, u"Gaya warna"}},
    {"REALISTIC", {{}, {}, {}, {}, u"Realistis"}},
    {"MODERN", {{}, {}, {}, {}, u"Modern"}},
    {"VIVID", {{}, {}, {}, {}, u"Cerah"}},
    {"ORIGINAL", {{}, {}, {}, {}, u"Asli"}},
    {"NATIVE", {{}, {}, {}, {}, u"Bawaan layar"}},
    {"FULL SCREEN", {{}, {}, {}, {}, u"Layar penuh"}},
    {"TOP CENTER", {u"En haut au centre", u"Oben mittig", u"In alto al centro", u"Arriba al centro", u"Atas tengah"}},
    {"TOP LEFT", {u"En haut à gauche", u"Oben links", u"In alto a sinistra", u"Arriba a la izquierda", u"Kiri atas"}},
    {"TOP RIGHT", {u"En haut à droite", u"Oben rechts", u"In alto a destra", u"Arriba a la derecha", u"Kanan atas"}},
    {"BOTTOM LEFT", {u"En bas à gauche", u"Unten links", u"In basso a sinistra", u"Abajo a la izquierda", u"Kiri bawah"}},
    {"BOTTOM CENTER", {u"En bas au centre", u"Unten mittig", u"In basso al centro", u"Abajo al centro", u"Bawah tengah"}},
    {"BOTTOM RIGHT", {u"En bas à droite", u"Unten rechts", u"In basso a destra", u"Abajo a la derecha", u"Kanan bawah"}},
    {"FPS OVERLAY", {u"Affichage FPS", u"FPS-Overlay", u"Overlay FPS", u"Superposici\u00f3n de FPS", u"Overlay FPS"}},
    {"SIMPLE", {u"Simple", u"Einfach", u"Semplice", u"Simple", u"Sederhana"}},
    {"LANGUAGE", {u"Langue", u"Sprache", u"Lingua", u"Idioma", u"Bahasa"}},
    {"AUDIO OUTPUT", {u"Sortie audio", u"Audioausgabe", u"Uscita audio", u"Salida de audio", u"Keluaran audio"}},
    {"CHEATS", {{}, {}, {}, {}, u"Cheat"}},
    {"ANDROID OPTIONS", {{}, {}, {}, {}, u"Opsi Android"}},
    {"LINUX OPTIONS", {{}, {}, {}, {}, u"Opsi Linux"}},
    {"CINEMATIC MODE", {{}, {}, {}, {}, u"Mode Sinematik"}},
    // cinematic mode's prompts
    {"MOVE", {u"Déplacer", u"Bewegen", u"Muovi", u"Mover", u"Gerak"}},
    {"LOOK", {u"Regarder", u"Umsehen", u"Guarda", u"Mirar", u"Lihat"}},
    {"HEIGHT", {u"Hauteur", u"Höhe", u"Altezza", u"Altura", u"Tinggi"}},
    {"ROLL", {u"Inclinaison", u"Neigung", u"Rollio", u"Giro", u"Miring"}},
    {"LEVEL", {u"Niveler", u"Ausrichten", u"Livella", u"Nivelar", u"Datar"}},
    {"FAST", {u"Rapide", u"Schnell", u"Veloce", u"Rápido", u"Cepat"}},
    {"ADD KEYFRAME", {u"Ajouter une clé", u"Keyframe setzen", u"Aggiungi chiave", u"Añadir clave", u"Tambah keyframe"}},
    {"UNDO KEYFRAME", {u"Retirer la dernière clé", u"Letzten Keyframe entfernen", u"Togli l'ultima chiave", u"Quitar la última clave", u"Hapus keyframe terakhir"}},
    {"CLEAR KEYFRAMES", {u"Effacer les clés", u"Keyframes löschen", u"Cancella chiavi", u"Borrar claves", u"Hapus semua keyframe"}},
    {"PLAY PATH", {u"Lire le trajet", u"Pfad abspielen", u"Riproduci percorso", u"Reproducir ruta", u"Putar jalur"}},
    {"PATH SPEED", {u"Vitesse du trajet", u"Pfadtempo", u"Velocità percorso", u"Velocidad de ruta", u"Kecepatan jalur"}},
    {"RESET CAMERA", {u"Réinitialiser la caméra", u"Kamera zurücksetzen", u"Ripristina camera", u"Restablecer cámara", u"Atur ulang kamera"}},
    {"HIDE MENU", {u"Masquer le menu", u"Menü ausblenden", u"Nascondi menu", u"Ocultar menú", u"Sembunyikan menu"}},
    {"EXIT", {u"Quitter", u"Beenden", u"Esci", u"Salir", u"Keluar"}},
    {"SELECT", {u"Choisir", u"Auswählen", u"Scegli", u"Elegir", u"Pilih"}},
    {"NEXT ITEM", {u"Élément suivant", u"Nächster Eintrag", u"Voce successiva", u"Siguiente opción", u"Item berikutnya"}},
    {"LIVE", {u"En direct", u"Live", u"Dal vivo", u"En vivo", u"Live"}},
    {"TAKE PHOTO", {u"Prendre une photo", u"Foto aufnehmen", u"Scatta foto", u"Hacer foto", u"Ambil foto"}},
    {"RECORD VIDEO", {u"Filmer une vidéo", u"Video aufnehmen", u"Registra video", u"Grabar vídeo", u"Rekam video"}},
    {"STOP RECORDING", {u"Arrêter l'enregistrement", u"Aufnahme beenden", u"Ferma registrazione", u"Detener grabación", u"Hentikan rekaman"}},
    {"PHOTO", {u"Photo", u"Foto", u"Foto", u"Foto", u"Foto"}},
    {"RECORD", {u"Filmer", u"Aufnehmen", u"Registra", u"Grabar", u"Rekam"}},
    {"REC", {u"REC", u"REC", u"REC", u"REC", u"REC"}},
    {"PHOTO SAVED TO PICTURES/BURNOUT3", {u"Photo enregistrée dans Pictures/Burnout3", u"Foto in Pictures/Burnout3 gespeichert", u"Foto salvata in Pictures/Burnout3", u"Foto guardada en Pictures/Burnout3", u"Foto tersimpan di Pictures/Burnout3"}},
    {"PHOTO SAVED TO SCREENSHOTS", {u"Photo enregistrée dans screenshots", u"Foto in screenshots gespeichert", u"Foto salvata in screenshots", u"Foto guardada en screenshots", u"Foto tersimpan di screenshots"}},
    {"THE PHOTO COULD NOT BE SAVED", {u"La photo n'a pas pu être enregistrée", u"Das Foto konnte nicht gespeichert werden", u"Impossibile salvare la foto", u"No se pudo guardar la foto", u"Foto gagal disimpan"}},
    {"CONTRIBUTOR", {u"Contributeur", u"Mitwirkender", u"Collaboratore", u"Colaborador", u"Kontributor"}},
    {"CONTRIBUTORS", {u"Contributeurs", u"Mitwirkende", u"Collaboratori", u"Colaboradores", u"Kontributor"}},
    // the replay's
    {"REPLAY", {u"Ralenti", u"Wiederholung", u"Replay", u"Repetición", u"Tayangan ulang"}},
    {"PLAY", {u"Lire", u"Abspielen", u"Riproduci", u"Reproducir", u"Putar"}},
    {"PAUSE", {u"Pause", u"Pause", u"Pausa", u"Pausa", u"Jeda"}},
    {"RESTART", {u"Recommencer", u"Neu starten", u"Ricomincia", u"Reiniciar", u"Ulangi dari awal"}},
    {"SPEED", {u"Vitesse", u"Tempo", u"Velocità", u"Velocidad", u"Kecepatan"}},
    {"CAMERA", {u"Caméra", u"Kamera", u"Camera", u"Cámara", u"Kamera"}},
    {"CAR", {u"Voiture", u"Auto", u"Auto", u"Coche", u"Mobil"}},
    {"LENGTH", {u"Durée", u"Länge", u"Durata", u"Duración", u"Durasi"}},
    {"CHASE", {u"Poursuite", u"Verfolgung", u"Inseguimento", u"Persecución", u"Belakang"}},
    {"TV", {u"TV", u"TV", u"TV", u"TV", u"TV"}},
    {"FREE", {u"Libre", u"Frei", u"Libera", u"Libre", u"Bebas"}},
    {"BUMPER", {u"Pare-chocs", u"Stoßstange", u"Paraurti", u"Parachoques", u"Bemper"}},
    {"AUTO", {u"Auto", u"Auto", u"Auto", u"Auto", u"Otomatis"}},
    {"SAVE VIDEO", {u"Enregistrer la vidéo", u"Video speichern", u"Salva video", u"Guardar vídeo", u"Simpan video"}},
    {"SAVING VIDEO", {u"Enregistrement de la vidéo", u"Video wird gespeichert", u"Salvataggio video", u"Guardando vídeo", u"Menyimpan video"}},
    {"B TO STOP", {u"B pour arrêter", u"B zum Stoppen", u"B per fermare", u"B para parar", u"B untuk berhenti"}},
    {"B / TAP TO STOP",{u"B / toucher pour arrêter", u"B / Tippen zum Stoppen", u"B / tocca per fermare", u"B / toca para parar", u"B / ketuk untuk berhenti"}},
    {"VIDEO SAVED TO MOVIES/BURNOUT3", {u"Vidéo enregistrée dans Movies/Burnout3", u"Video in Movies/Burnout3 gespeichert", u"Video salvato in Movies/Burnout3", u"Vídeo guardado en Movies/Burnout3", u"Video tersimpan di Movies/Burnout3"}},
    {"THE VIDEO COULD NOT BE SAVED", {u"La vidéo n'a pas pu être enregistrée", u"Das Video konnte nicht gespeichert werden", u"Impossibile salvare il video", u"No se pudo guardar el vídeo", u"Video gagal disimpan"}},
    {"YOU", {u"Vous", u"Du", u"Tu", u"Tú", u"Kamu"}},
    {"WHOLE RACE", {u"Course entière", u"Ganzes Rennen", u"Gara intera", u"Carrera entera", u"Seluruh balapan"}},
    {"LAST MINUTE", {u"Dernière minute", u"Letzte Minute", u"Ultimo minuto", u"Último minuto", u"Menit terakhir"}},
    {"PLAY / PAUSE", {u"Lire / pause", u"Abspielen / Pause", u"Riproduci / pausa", u"Reproducir / pausa", u"Putar / jeda"}},
    {"WIND", {u"Défiler", u"Spulen", u"Scorri", u"Avanzar", u"Mundur / maju"}},
    {"INFINITE NITROUS", {{}, {}, {}, {}, u"Nitro tak terbatas"}},
    {"INFINITE SPEEDBREAKER", {{}, {}, {}, {}, u"Speedbreaker tak terbatas"}},
    {"MAX CASH", {{}, {}, {}, {}, u"Uang maksimal"}},
    {"NO POLICE", {{}, {}, {}, {}, u"Tanpa polisi"}},
    {"UNLOCK ALL", {{}, {}, {}, {}, u"Buka semua"}},
    {"NO TRAFFIC", {{}, {}, {}, {}, u"Tanpa lalu lintas"}},
    {"AUTO SHIFT IN DRAG", {{}, {}, {}, {}, u"Gigi otomatis di drag"}},
    {"SKIP MOVIES", {{}, {}, {}, {}, u"Lewati video"}},
    {"HUD LOG", {{}, {}, {}, {}, u"Log HUD"}},
    {"GPU LOG", {{}, {}, {}, {}, u"Log GPU"}},
    {"PERFORMANCE LOG", {{}, {}, {}, {}, u"Log performa"}},
    {"DEVELOPER", {{}, {}, {}, {}, u"Pengembang"}},
    {"SKIP HUD DRAWS", {{}, {}, {}, {}, u"Lewati gambar HUD"}},
    {"CONTROLS OPACITY", {{}, {}, {}, {}, u"Transparansi kontrol"}},
    {"THEME", {{}, {}, {}, {}, u"Tema"}},
    {"UPLOAD ATTACK IMAGE", {{}, {}, {}, {}, u"Unggah gambar menyerang"}},
    {"UPLOAD DEFENSE IMAGE", {{}, {}, {}, {}, u"Unggah gambar bertahan"}},
    {"UPLOAD D-PAD IMAGE", {{}, {}, {}, {}, u"Unggah gambar D-pad"}},
    {"DOWNLOAD EXAMPLE IMAGES", {{}, {}, {}, {}, u"Unduh gambar contoh"}},
    {"TOUCHSCREEN", {{}, {}, {}, {}, u"Layar sentuh"}},
    {"ANALOG MODE", {{}, {}, {}, {}, u"Mode analog"}},
    {"CHECK UPDATE", {{}, {}, {}, {}, u"Cek pembaruan"}},
    {"REPORT BUG", {{}, {}, {}, {}, u"Laporkan bug"}},
    {"Check now", {{}, {}, {}, {}, u"Cek sekarang"}},
    {"Send", {{}, {}, {}, {}, u"Kirim"}},
    {"GAMEPAD", {u"Manette", u"Gamepad", u"Gamepad", u"Mando", u"Gamepad"}},
    {"MATCH LAYOUT", {{}, {}, {}, {}, u"Tata letak pertandingan"}},
    {"MATCH BUTTONS", {{}, {}, {}, {}, u"Tombol pertandingan"}},
    {"MENU BUTTONS", {{}, {}, {}, {}, u"Tombol menu"}},
    {"ALL", {{}, {}, {}, {}, u"SEMUA"}},
    {"ATTACK", {{}, {}, {}, {}, u"MENYERANG"}},
    {"DEFENSE", {{}, {}, {}, {}, u"BERTAHAN"}},
    {"HAS BALL", {{}, {}, {}, {}, u"PEGANG BOLA"}},
    {"NO BALL", {{}, {}, {}, {}, u"TANPA BOLA"}},
    {"AUTO (HAS BALL)", {{}, {}, {}, {}, u"AUTO (PEGANG BOLA)"}},
    {"AUTO (NO BALL)", {{}, {}, {}, {}, u"AUTO (TANPA BOLA)"}},
    {"FLOATING", {{}, {}, {}, {}, u"Mengambang"}},
    {"FIXED", {{}, {}, {}, {}, u"Tetap"}},
    {"CONTROLS SIZE", {{}, {}, {}, {}, u"Ukuran kontrol"}},
    {"BUTTON", {{}, {}, {}, {}, u"Tombol"}},
    {"SELECT BUTTON", {{}, {}, {}, {}, u"Pilih tombol"}},
    {"BUTTON SIZE", {{}, {}, {}, {}, u"Ukuran tombol"}},
    {"BUTTON POSITION X", {{}, {}, {}, {}, u"Posisi tombol X"}},
    {"BUTTON POSITION Y", {{}, {}, {}, {}, u"Posisi tombol Y"}},
    {"BUTTON OPACITY", {{}, {}, {}, {}, u"Transparansi tombol"}},
    {"BUTTON SHOWN", {{}, {}, {}, {}, u"Tombol tampil"}},
    {"SPEEDOMETER", {u"Compteur de vitesse", u"Tachometer", u"Tachimetro", u"Velocímetro", u"Spidometer"}},
    {"MINIMAP", {u"Mini-carte", u"Minikarte", u"Minimappa", u"Minimapa", u"Peta mini"}},
    {"ZOOM IN", {u"Zoom avant", u"Vergrößern", u"Ingrandisci", u"Acercar", u"Perbesar"}},
    {"ZOOM OUT", {u"Zoom arrière", u"Verkleinern", u"Riduci", u"Alejar", u"Perkecil"}},
    {"RACE INFO", {u"Infos de course", u"Renninfo", u"Info gara", u"Info de carrera", u"Info balapan"}},
    {"EDIT CONTROLS POSITION", {{}, {}, {}, {}, u"Ubah posisi kontrol"}},
    {"EDIT LAYOUT", {u"Modifier", u"Anpassen", u"Modifica", u"Editar", u"Atur posisi"}},
    {"CREDITS", {u"Crédits", u"Mitwirkende", u"Crediti", u"Créditos", u"Kredit"}},
    {"ANDROID PORT", {u"Portage Android", u"Android-Portierung", u"Porting Android", u"Port de Android", u"Port Android"}},
    {"RECOMPILER AND RUNTIME", {u"Recompilateur et runtime", u"Recompiler und Laufzeit", u"Ricompilatore e runtime", u"Recompilador y runtime", u"Recompiler dan runtime"}},
    {"LIBRARIES", {u"Bibliothèques", u"Bibliotheken", u"Librerie", u"Bibliotecas", u"Pustaka"}},
    {"VERSION", {u"Version", u"Version", u"Versione", u"Versión", u"Versi"}},
    {"XBOX REFERENCES", {u"Références Xbox", u"Xbox-Referenzen", u"Riferimenti Xbox", u"Referencias de Xbox", u"Referensi Xbox"}},

    // their values
    {"FULLSCREEN", {u"Plein écran", u"Vollbild", u"Schermo intero", u"Pantalla completa", u"Layar penuh"}},
    {"WINDOWED", {u"Fenêtré", u"Fenster", u"Finestra", u"Ventana", u"Jendela"}},
    {"BORDERLESS", {u"Fenêtré sans bordure", u"Randloses Fenster", u"Finestra senza bordi", u"Ventana sin bordes", u"Jendela tanpa bingkai"}},
    {"ON", {u"Oui", u"Ein", u"Sì", u"Sí", u"Aktif"}},
    {"OFF", {u"Non", u"Aus", u"No", u"No", u"Mati"}},
    {"UNLIMITED", {u"Illimité", u"Unbegrenzt", u"Illimitato", u"Ilimitado", u"Tanpa batas"}},
    {"REFRESH RATE", {u"Fréquence de rafraîchissement", u"Bildwiederholfrequenz", u"Frequenza di aggiornamento", u"Frecuencia de actualización", u"Refresh rate layar"}},
    {"AUTOMATIC", {u"Automatique", u"Automatisch", u"Automatico", u"Automático", u"Otomatis"}},
    {"NOT SUPPORTED", {u"Non pris en charge", u"Nicht unterstützt", u"Non supportato", u"No compatible", u"Tidak didukung"}},
    {"MONO", {u"Mono", u"Mono", u"Mono", u"Mono", u"Mono"}},
    {"2.0 STEREO", {u"2.0 Stéréo", u"2.0 Stereo", u"2.0 Stereo", u"2.0 Estéreo", u"2.0 Stereo"}},
    {"5.1 SURROUND", {u"5.1 Surround", u"5.1 Surround", u"5.1 Surround", u"5.1 Envolvente", u"5.1 Surround"}},
    {"(DEFAULT)", {u"(par défaut)", u"(Standard)", u"(predefinito)", u"(por defecto)", u"(bawaan)"}},
    {"(RESTART)", {u"(redémarrage)", u"(Neustart)", u"(riavvio)", u"(reinicio)", u"(mulai ulang)"}},
    {"ENGLISH", {u"Anglais", u"Englisch", u"Inglese", u"Inglés", u"Inggris"}},
    {"FRENCH", {u"Français", u"Französisch", u"Francese", u"Francés", u"Prancis"}},
    {"GERMAN", {u"Allemand", u"Deutsch", u"Tedesco", u"Alemán", u"Jerman"}},
    {"ITALIAN", {u"Italien", u"Italienisch", u"Italiano", u"Italiano", u"Italia"}},
    {"SPANISH", {u"Espagnol", u"Spanisch", u"Spagnolo", u"Español", u"Spanyol"}},
    // its own name in every language, so it can be found from any of them
    {"INDONESIAN", {u"Bahasa Indonesia", u"Bahasa Indonesia", u"Bahasa Indonesia", u"Bahasa Indonesia", u"Bahasa Indonesia"}},
    {"OPEN", {{}, {}, {}, {}, u"Buka"}},
    {"CHECK UPDATE", {u"Rechercher des mises à jour", u"Nach Updates suchen", u"Cerca aggiornamenti", u"Buscar actualizaciones", u"Cek pembaruan"}},
    {"CHECK", {u"Rechercher", u"Suchen", u"Cerca", u"Buscar", u"Cek"}},
    {"DEFAULT", {{}, {}, {}, {}, u"Bawaan"}},

    {"SETTINGS PANEL", {u"Panneau des paramètres", u"Einstellungsmenü", u"Pannello impostazioni", u"Panel de configuración", u"Panel pengaturan"}},

    // the Xbox pad's inputs, the KEYBOARD and CONTROLLER pages' rows
    {"BLACK", {{}, {}, {}, {}, u"Tombol hitam"}},
    {"WHITE", {{}, {}, {}, {}, u"Tombol putih"}},
    {"LEFT TRIGGER", {{}, {}, {}, {}, u"Trigger kiri"}},
    {"RIGHT TRIGGER", {{}, {}, {}, {}, u"Trigger kanan"}},
    {"DPAD UP", {{}, {}, {}, {}, u"D-pad atas"}},
    {"DPAD DOWN", {{}, {}, {}, {}, u"D-pad bawah"}},
    {"DPAD LEFT", {{}, {}, {}, {}, u"D-pad kiri"}},
    {"DPAD RIGHT", {{}, {}, {}, {}, u"D-pad kanan"}},
    {"LEFT THUMB", {{}, {}, {}, {}, u"Tekan analog kiri"}},
    {"RIGHT THUMB", {{}, {}, {}, {}, u"Tekan analog kanan"}},
    {"LEFT STICK UP", {{}, {}, {}, {}, u"Analog kiri atas"}},
    {"LEFT STICK DOWN", {{}, {}, {}, {}, u"Analog kiri bawah"}},
    {"LEFT STICK LEFT", {{}, {}, {}, {}, u"Analog kiri ke kiri"}},
    {"LEFT STICK RIGHT", {{}, {}, {}, {}, u"Analog kiri ke kanan"}},
    {"RIGHT STICK UP", {{}, {}, {}, {}, u"Analog kanan atas"}},
    {"RIGHT STICK DOWN", {{}, {}, {}, {}, u"Analog kanan bawah"}},
    {"RIGHT STICK LEFT", {{}, {}, {}, {}, u"Analog kanan ke kiri"}},
    {"RIGHT STICK RIGHT", {{}, {}, {}, {}, u"Analog kanan ke kanan"}},

    // a hint's "PRESS (A) :" with the key in place of the button
    {"PRESS", {u"Appuyez sur", u"Drücke", u"Premi", u"Pulsa", u"Tekan"}},

    // the F10 panel's own
    {"SETTINGS", {u"Paramètres", u"Einstellungen", u"Impostazioni", u"Configuración", u"Pengaturan"}},
    {"ACCEPT", {u"Accepter", u"Annehmen", u"Accetta", u"Aceptar", u"Terima"}},
    {"BACK", {u"Retour", u"Zurück", u"Indietro", u"Atrás", u"Kembali"}},
    {"DEFAULTS", {u"Par défaut", u"Standard", u"Predefiniti", u"Por defecto", u"Bawaan"}},
    {"MOUSE", {u"Souris", u"Maus", u"Mouse", u"Ratón", u"Mouse"}},
    {"KEYBOARD", {u"Clavier", u"Tastatur", u"Tastiera", u"Teclado", u"Keyboard"}},
    {"Press a key or mouse button to bind, Escape cancels", {u"Appuyez sur une touche ou un bouton de souris, Échap pour annuler", u"Taste oder Maustaste drücken, Escape bricht ab", u"Premi un tasto o un pulsante del mouse, Esc per annullare", u"Pulsa una tecla o un botón del ratón, Escape para cancelar", u"Tekan tombol keyboard atau mouse untuk mengatur, Escape untuk batal"}},
    {"Right click or Delete clears the key", {u"Clic droit ou Suppr pour effacer la touche", u"Rechtsklick oder Entf löscht die Taste", u"Clic destro o Canc per cancellare il tasto", u"Clic derecho o Supr para borrar la tecla", u"Klik kanan atau Delete untuk menghapus tombol"}},
    {"CONTROLLER", {u"Manette", u"Controller", u"Controller", u"Mando", u"Controller"}},
    {"PRESS A BUTTON", {u"Appuyez sur un bouton", u"Taste drücken", u"Premi un pulsante", u"Pulsa un botón", u"Tekan tombol"}},
    {"Press a button on the controller to bind, wait 5 seconds to cancel", {u"Appuyez sur un bouton de la manette, attendez 5 secondes pour annuler", u"Controller-Taste drücken, 5 Sekunden warten bricht ab", u"Premi un pulsante del controller, attendi 5 secondi per annullare", u"Pulsa un botón del mando, espera 5 segundos para cancelar", u"Tekan tombol di controller untuk mengatur, tunggu 5 detik untuk batal"}},
    {"Right click or Delete restores the default", {u"Clic droit ou Suppr pour rétablir la valeur par défaut", u"Rechtsklick oder Entf stellt den Standard wieder her", u"Clic destro o Canc per ripristinare il predefinito", u"Clic derecho o Supr para restaurar el predeterminado", u"Klik kanan atau Delete untuk kembali ke bawaan"}},

    // the touch layout editor
    {"RESET", {{}, {}, {}, {}, u"Atur ulang"}},
    {"CANCEL", {{}, {}, {}, {}, u"Batal"}},
    {"HIDE", {{}, {}, {}, {}, u"Sembunyikan"}},
    {"SHOW", {{}, {}, {}, {}, u"Tampilkan"}},
    {"DONE", {{}, {}, {}, {}, u"Selesai"}},
    {"MENUS", {{}, {}, {}, {}, u"Menu"}},
    {"RACE", {{}, {}, {}, {}, u"Balapan"}},
    {"MENU CONTROLS: DRAG TO MOVE, PINCH OR - + TO RESIZE", {{}, {}, {}, {}, u"Kontrol menu: seret untuk memindah, cubit atau - + untuk mengubah ukuran"}},

    // a menu's A and B pills over the touch controls
    {"ENTER", {{}, {}, {}, {}, u"Pilih"}},
    {"CLOSE", {{}, {}, {}, {}, u"Tutup"}},
    {"PREV", {{}, {}, {}, {}, u"Mundur"}},
    {"NEXT", {{}, {}, {}, {}, u"Maju"}},

    // the message boxes before the game runs (native/). Whole sentences need every language: one with no text in
    // a language would have its words swapped one by one ("GAME", "ON", ...)
    {"is a different release of the game than this build was made from, and will most likely crash.\n\nStart it "
     "anyway?",
     {u"est une autre version du jeu que celle de cette build, et plantera très probablement.\n\nLe lancer quand "
      u"même ?",
      u"ist eine andere Version des Spiels als die, aus der dieser Build gemacht wurde, und stürzt sehr "
      u"wahrscheinlich ab.\n\nTrotzdem starten?",
      u"è una versione del gioco diversa da quella di questa build, e molto probabilmente andrà in crash.\n\n"
      u"Avviarlo comunque?",
      u"es una versión del juego distinta de la de esta build, y lo más probable es que se cierre.\n\n¿Iniciarlo "
      u"de todos modos?",
      u"adalah rilis game yang berbeda dari yang dipakai build ini, dan kemungkinan besar akan crash.\n\nTetap "
      u"jalankan?"}},
    {"YES", {u"Oui", u"Ja", u"Sì", u"Sí", u"Ya"}},
    {"NO", {u"Non", u"Nein", u"No", u"No", u"Tidak"}},
    {"The game failed to start, see the log in the logs folder.",
     {u"Le jeu n'a pas pu démarrer, voir le journal dans le dossier logs.",
      u"Das Spiel konnte nicht starten, siehe das Protokoll im Ordner logs.",
      u"Il gioco non è riuscito ad avviarsi, vedi il log nella cartella logs.",
      u"El juego no pudo iniciarse, consulta el registro en la carpeta logs.",
      u"Game gagal dimulai, lihat log di folder logs."}},
};

bool Same(std::string_view a, std::string_view b) {
    auto upper = [](char c) { return char(std::toupper(uint8_t(c))); };
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [&](char x, char y) {
               return upper(x) == upper(y);
           });
}

bool WordChar(char c) { return std::isalnum(uint8_t(c)) != 0; }

// the language the game booted in, -1 for English or one this disc cannot boot in
int Language() {
    static const int language = [] {
        if (!game::LanguageAvailable(game::BootLanguage())) return -1;
        auto at = std::find(std::begin(game::kLanguages), std::end(game::kLanguages), game::BootLanguage());
        return at == std::end(game::kLanguages) ? -1 : int(at - std::begin(game::kLanguages)) - 1;
    }();
    return language;
}

// null where the entry has none in this language, so the English shows
const char16_t* Translation(std::string_view english) {
    for (const Entry& e : kEntries)
        if (Same(e.english, english)) return e.text[Language()].empty() ? nullptr : e.text[Language()].data();
    return nullptr;
}

// the longest phrase with a translation from text[at], at a word start; end set past it
const char16_t* PhraseAt(std::string_view text, size_t at, size_t& end) {
    if (at && WordChar(text[at - 1])) return nullptr;
    for (end = text.size(); end > at; end--) {
        if (end < text.size() && WordChar(text[end])) continue;
        if (const char16_t* found = Translation(text.substr(at, end - at))) return found;
    }
    return nullptr;
}

// latin 1 lower case to upper; 0xF7 is the division sign
char16_t Upper(char16_t c) {
    bool lower = (c >= u'a' && c <= u'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7);
    return lower ? char16_t(c - 0x20) : c;
}

void AppendUtf8(std::string& out, char16_t c) {
    if (c < 0x80) {
        out += char(c);
    } else if (c < 0x800) {
        out += char(0xC0 | c >> 6);
        out += char(0x80 | (c & 0x3F));
    } else {
        out += char(0xE0 | c >> 12);
        out += char(0x80 | ((c >> 6) & 0x3F));
        out += char(0x80 | (c & 0x3F));
    }
}

}  // namespace

std::string app::Ui(std::string_view text, bool caps) {
    if (Language() < 0) return std::string(text);
    // the panel's thread and the game's
    static std::mutex lock;
    static std::map<std::string, std::string> cache;
    std::lock_guard guard(lock);
    std::string key = std::string(text) + (caps ? "\1" : "\2");
    if (auto it = cache.find(key); it != cache.end()) return it->second;
    std::string out;
    size_t i = 0;
    while (i < text.size()) {
        size_t end = 0;
        const char16_t* found = PhraseAt(text, i, end);
        if (!found) {
            out += text[i++];
            continue;
        }
        for (; *found; found++) AppendUtf8(out, caps ? Upper(*found) : *found);
        i = end;
    }
    return cache[key] = out;
}

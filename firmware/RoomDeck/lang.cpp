#include "lang.h"

struct Entry {
  const char* english;
  const char* translated;
};

static const Entry kDutch[] = {
    // Navigation
    {"Rooms", "Kamers"},
    {"Music", "Muziek"},
    {"Queue", "Wachtrij"},
    {"Groups", "Groepen"},
    {"Settings", "Instellingen"},
    // Keyboard
    {"Del", "Wis"},
    {"space", "spatie"},
    {"Too short: at least %s characters", "Te kort: minstens %s tekens"},
    // Now Playing and sleep timer
    {"No wifi", "Geen wifi"},
    {"Connecting to %s", "Verbinden met %s"},
    {"Choose your network in Settings", "Kies je netwerk bij Instellingen"},
    {"One moment", "Even geduld"},
    {"Looking for speakers", "Speakers zoeken"},
    {"Unknown track", "Onbekend nummer"},
    {"No music", "Geen muziek"},
    {"No speaker", "Geen speaker"},
    {"TV sound", "Tv-geluid"},
    {"Sleep timer", "Slaaptimer"},
    {"minutes", "minuten"},
    {"Turn timer off", "Timer uitzetten"},
    {"Music stops in 1 minute", "De muziek stopt over 1 minuut"},
    {"Music stops in %s minutes", "De muziek stopt over %s minuten"},
    {"Stop the music after", "De muziek stopt vanzelf na"},
    // Rooms
    {"Stop all", "Alles stoppen"},
    {"Playing", "Speelt"},
    {"Not playing", "Speelt niet"},
    {"1 room", "1 kamer"},
    {"%s rooms", "%s kamers"},
    // Alarms
    {"Alarms", "Wekkers"},
    {"New alarm", "Nieuwe wekker"},
    {"Mo", "Ma"},
    {"Tu", "Di"},
    {"We", "Wo"},
    {"Th", "Do"},
    {"Fr", "Vr"},
    {"Sa", "Za"},
    {"Su", "Zo"},
    {"Every day", "Elke dag"},
    {"Mo-Fr", "Ma-Vr"},
    {"Weekend", "Weekend"},
    {"Once", "Eenmalig"},
    {"Every week", "Elke week"},
    {"Unknown room", "Onbekende kamer"},
    {"Delete? Tap again", "Wissen? Tik nog eens"},
    {"Setting...", "Wordt gezet..."},
    {"No alarms yet. Tap + to add one.", "Nog geen wekkers. Tik op + voor een nieuwe."},
    {"Loading alarms", "Wekkers laden"},
    {"Sonos chime", "Sonos-beltoon"},
    {"Unknown source", "Onbekende bron"},
    {"Room", "Kamer"},
    {"Set alarm", "Wekker zetten"},
    {"This alarm no longer exists", "Deze wekker bestaat niet meer"},
    {"There is already an alarm at that time", "Er staat al een wekker op dat uur"},
    // Volume
    {"Group", "Groep"},
    // Music
    {"My NAS", "Mijn NAS"},
    {"Loading favorites", "Favorieten laden"},
    {"No favorites or playlists in Sonos", "Geen favorieten of playlists in Sonos"},
    {"Favorite", "Favoriet"},
    {"Radio", "Radio"},
    {"Playlist", "Playlist"},
    {"Artists", "Artiesten"},
    {"Albums", "Albums"},
    {"All tracks", "Alle nummers"},
    {"Artist", "Artiest"},
    {"Album", "Album"},
    {"1 album", "1 album"},
    {"%s albums", "%s albums"},
    {"1 track", "1 nummer"},
    {"%s tracks", "%s nummers"},
    {"Untitled", "Zonder titel"},
    {"Is the music server running?", "Staat de muziekserver aan?"},
    {"Nothing found", "Niets gevonden"},
    {"Loading...", "Laden..."},
    {"Search artist, album or track", "Zoek artiest, album of nummer"},
    {"Music server address (empty = off)", "Adres van de muziekserver (leeg = uit)"},
    {"Play", "Afspelen"},
    {"Add to queue", "In wachtrij"},
    {"Try again", "Opnieuw"},
    {"Change address", "Adres wijzigen"},
    {"Go to letter", "Ga naar letter"},
    {"The music server does not answer", "De muziekserver antwoordt niet"},
    {"The music server returned error %s", "De muziekserver gaf fout %s"},
    {"The answer of the music server is too large", "Het antwoord van de muziekserver is te groot"},
    {"The answer of the music server is unreadable", "Het antwoord van de muziekserver is onleesbaar"},
    {"No tracks found", "Geen nummers gevonden"},
    {"Could not read the playlist", "Playlist lezen mislukt"},
    {"Loading playlist: %s", "Playlist laden: %s"},
    {"No track of %s is on your NAS any more", "Geen enkel nummer van %s staat nog op je NAS"},
    {"1 track is no longer on your NAS", "1 nummer niet meer gevonden op je NAS"},
    {"%s tracks are no longer on your NAS", "%s nummers niet meer gevonden op je NAS"},
    // Queue
    {"Clear", "Wissen"},
    {"Sure?", "Zeker?"},
    {"Loading queue", "Wachtrij laden"},
    {"Next", "Volgende"},
    {"Nothing up next", "Geen volgende nummers"},
    {"and %s more", "en nog %s nummers"},
    {"%s up next", "%s volgende"},
    {"Track", "Nummer"},
    {"Queue incomplete: %s", "Wachtrij onvolledig: %s"},
    {"could not add the track", "toevoegen mislukt"},
    {"1 track added to the queue", "1 nummer in de wachtrij gezet"},
    {"%s tracks added to the queue", "%s nummers in de wachtrij gezet"},
    {"The queue has changed. Please try again.", "De wachtrij was intussen veranderd. Probeer het nog eens."},
    {"Could not change the queue. Please try again.", "De wachtrij wijzigen lukte niet. Probeer het nog eens."},
    // Groups
    {"Grouping", "Groeperen"},
    {"Apply", "Toepassen"},
    {"Ungroup", "Ontgroepen"},
    {"Save", "Bewaren"},
    {"Delete", "Wissen"},
    {"Everywhere", "Overal"},
    {"There are already %s quick groups. Delete one first.", "Er zijn al %s snelle groepen. Wis er eerst een."},
    {"On its own", "Los"},
    {"In this group", "In deze groep"},
    {"Being controlled", "Wordt bediend"},
    {"Other music", "Speelt iets anders"},
    {"In another group", "In andere groep"},
    {"One moment, grouping the speakers", "Even geduld, de speakers worden gegroepeerd"},
    {"Tick at least one room", "Vink minstens een kamer aan"},
    {"TV sound from %s plays in the ticked rooms", "Tv-geluid van %s speelt in de aangevinkte kamers"},
    {"Music from %s plays in the ticked rooms", "Muziek van %s speelt in de aangevinkte kamers"},
    {"New group; the TV in %s keeps playing", "Nieuwe groep; de tv in %s speelt apart verder"},
    {"The music from %s moves to these rooms", "De muziek van %s verhuist naar deze kamers"},
    {"New group without %s", "Nieuwe groep zonder %s"},
    {"Busy...", "Bezig..."},
    {"Not every speaker confirmed the group", "Niet alle speakers hebben de groep bevestigd"},
    // Settings
    {"Password for %s", "Wachtwoord van %s"},
    {"Looking for networks...", "Netwerken zoeken..."},
    {"Connected to %s", "Verbonden met %s"},
    {"Not connected", "Niet verbonden"},
    {"Strong signal", "Sterk signaal"},
    {"Good signal", "Goed signaal"},
    {"Weak signal", "Zwak signaal"},
    {"connected", "verbonden"},
    {"no password", "geen wachtwoord"},
    {"No networks found", "Geen netwerken gevonden"},
    {"Could not connect to %s. Is the password right?", "Verbinden met %s mislukt. Klopt het wachtwoord?"},
    {"Brightness", "Schermhelderheid"},
    {"Auto dim", "Auto-dimming"},
    {"After %s sec", "Na %s sec"},
    {"Screensaver", "Schermbeveiliging"},
    {"Clock + cover", "Klok + hoes"},
    {"Bass", "Bas"},
    {"Treble", "Hoge tonen"},
    {"Music server (NAS)", "Muziekserver (NAS)"},
    {"Not set", "Niet ingesteld"},
    {"Language", "Taal"},
    {"Keyboard", "Toetsenbord"},
    {"Show touch point (test)", "Toon aanraakpunt (test)"},
    {"Version %s", "Versie %s"},
    {"%s kB free", "%s kB vrij"},
    {"1 speaker online", "1 speaker online"},
    {"%s speakers online", "%s speakers online"},
    {"Searching...", "Zoeken..."},
    {"Command failed", "Opdracht mislukt"},
    {"No GT911 touch controller found", "Geen GT911-touch gevonden"},
    // Screensaver
    {"Dimmed", "Gedimd"},
    {"Tap to wake", "Tik om te ontwaken"},
    {"Sunday", "Zondag"},
    {"Monday", "Maandag"},
    {"Tuesday", "Dinsdag"},
    {"Wednesday", "Woensdag"},
    {"Thursday", "Donderdag"},
    {"Friday", "Vrijdag"},
    {"Saturday", "Zaterdag"},
    {"January", "januari"},
    {"February", "februari"},
    {"March", "maart"},
    {"April", "april"},
    {"May", "mei"},
    {"June", "juni"},
    {"July", "juli"},
    {"August", "augustus"},
    {"September", "september"},
    {"October", "oktober"},
    {"November", "november"},
    {"December", "december"},
};

static Language g_language = Language::English;

void setLanguage(Language language) { g_language = language; }
Language language() { return g_language; }
const char* languageName(Language language) { return language == Language::Dutch ? "Nederlands" : "English"; }

const char* tr(const char* english) {
  if (g_language == Language::Dutch) {
    for (const Entry& e : kDutch) {
      if (strcmp(e.english, english) == 0) return e.translated;
    }
  }
  return english;
}

String trf(const char* english, const String& value) {
  String out = tr(english);
  int at = out.indexOf("%s");
  return at < 0 ? out : out.substring(0, at) + value + out.substring(at + 2);
}

String trn(int count, const char* one, const char* many) {
  return count == 1 ? String(tr(one)) : trf(many, String(count));
}

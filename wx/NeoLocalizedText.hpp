#pragma once
#include "NeoWxUi.hpp"
#include "NeoSettings.hpp"
#include <gff/AppModel.hpp>
#include <gff/GffText.hpp>
#include <neoshared/ResourceDocument.hpp>
#include <neoshared/game/Installation.hpp>
#include <twoda/TwoDAFile.hpp>
#include <wx/button.h>
#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/listctrl.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace neoloc {
enum class Game {Unknown,Kotor1,Kotor2,Other};
struct Context {
    Game game{Game::Unknown};
    const neotlk::TlkLookup* tlk{};
    std::filesystem::path tlkPath;
    std::function<std::optional<neoshared::ResourceDocument>(const std::string&,std::uint16_t)> resources;
};

// Token names and parameters come from the selected game's StringTokens.2da.
// Type meanings follow CTlkTable::OpenFile and CSWTlkTable::GetTokenValue in Odyssey.
inline std::string tokenDescription(int type,bool k2) {
    switch(type) {
    case 0:return "Fixed localized GUI string.";
    case 1:return "Localized string selected by the current token object's gender.";
    case 2:return k2?"Player character's full name.":"Current token creature's full name.";
    case 3:return k2?"Player character's first name.":"Current token creature's first name.";
    case 4:return k2?"Player character's last name.":"Current token creature's last name.";
    case 5:return "Current creature's race name.";
    case 6:return "Current creature's lowercase race name.";
    case 7:return "Current creature's race/subrace string.";
    case 8:return "Current creature's first class name.";
    case 9:return "Current creature's lowercase first class name.";
    case 10:return "Current creature's level in its first class.";
    case 11:return "Current creature's alignment name.";
    case 12:return "Current creature's lowercase alignment name.";
    case 14:return "Localized string selected by good, neutral or evil alignment.";
    case 15:return "Current module year.";
    case 16:return "Current module hour on a 12-hour clock.";
    case 17:return "Current module month.";
    case 18:return "Localized time-of-day string based on the module's dawn and dusk.";
    case 19:case 20:return "Text parsing control: starts or resumes conditional omission using the game's current parsing flag.";
    case 21:return "Text parsing control: produces no visible text.";
    case 22:return "Text parsing control: ends conditional omission.";
    case 23:return k2?"Player character's full name (PC version).":"Name of the current player record.";
    case 24:return "Character specified by the table's token value.";
    case 25:return "Displayed key for the input event and primary/secondary binding specified by the table.";
    case 26:return "Localized mouse-button name, respecting swapped mouse buttons.";
    case 27:if(k2)return "K2 bounty: the 300NAR_Bounty global multiplied by 500.";break;
    }
    return {};
}

class TokenDialog final : public wxDialog {
public:
    TokenDialog(wxWindow* parent,const Context& context)
        :wxDialog(parent,wxID_ANY,"Insert text token",wxDefaultPosition,parent->FromDIP(wxSize(790,520)),wxDEFAULT_DIALOG_STYLE|wxRESIZE_BORDER) {
        auto* box=new wxBoxSizer(wxVERTICAL);auto* tools=new wxBoxSizer(wxHORIZONTAL);
        game_=new wxChoice(this,wxID_ANY);game_->Append("Choose game");game_->Append("KotOR (K1)");game_->Append("The Sith Lords (K2)");
        game_->SetSelection(context.game==Game::Kotor1?1:context.game==Game::Kotor2?2:0);tools->Add(game_,0,wxALL,6);
        auto* load=new wxButton(this,wxID_ANY,"Load stringtokens.2da...");tools->Add(load,0,wxALL,6);box->Add(tools,0,wxEXPAND);
        source_=new wxStaticText(this,wxID_ANY,"Load the token table for the selected game.",wxDefaultPosition,wxDefaultSize,wxST_ELLIPSIZE_END);
        box->Add(source_,0,wxEXPAND|wxALL,6);
        list_=new wxListCtrl(this,wxID_ANY,wxDefaultPosition,wxDefaultSize,wxLC_REPORT|wxLC_SINGLE_SEL);
        list_->AppendColumn("Token",wxLIST_FORMAT_LEFT,FromDIP(190));list_->AppendColumn("Meaning",wxLIST_FORMAT_LEFT,FromDIP(545));box->Add(list_,1,wxEXPAND|wxALL,6);
        auto* custom=new wxBoxSizer(wxHORIZONTAL);custom->Add(new wxStaticText(this,wxID_ANY,"Custom token number"),0,wxALIGN_CENTER_VERTICAL|wxALL,6);
        number_=new wxSpinCtrl(this,wxID_ANY,"10",wxDefaultPosition,FromDIP(wxSize(120,-1)),wxSP_ARROW_KEYS,0,2147483647,10);custom->Add(number_,0,wxALL,6);
        auto* insertCustom=new wxButton(this,wxID_ANY,"Insert custom token");custom->Add(insertCustom,0,wxALL,6);box->Add(custom,0,wxEXPAND);
        auto* note=new wxStaticText(this,wxID_ANY,"Custom tokens use <CUSTOMn>. Numbers 0 through 9 are reserved by the engine; scripts set other values. Tokens need the appropriate runtime context and are not evaluated here.");note->Wrap(FromDIP(745));box->Add(note,0,wxEXPAND|wxALL,6);
        box->Add(CreateButtonSizer(wxOK|wxCANCEL),0,wxALIGN_RIGHT|wxALL,6);SetSizer(box);
        insert_=static_cast<wxButton*>(FindWindow(wxID_OK));insert_->SetLabel("Insert selected");insert_->Disable();
        game_->Bind(wxEVT_CHOICE,[this,insertCustom](wxCommandEvent&){populate();insertCustom->Enable(game_->GetSelection()!=0);});
        insertCustom->Enable(game_->GetSelection()!=0);
        insertCustom->Bind(wxEVT_BUTTON,[this](wxCommandEvent&){token_="<CUSTOM"+std::to_string(number_->GetValue())+">";EndModal(wxID_OK);});
        list_->Bind(wxEVT_LIST_ITEM_SELECTED,[this](wxListEvent& e){insert_->Enable(supported_.at(std::size_t(e.GetIndex())));});
        list_->Bind(wxEVT_LIST_ITEM_DESELECTED,[this](wxListEvent&){insert_->Disable();});
        list_->Bind(wxEVT_LIST_ITEM_ACTIVATED,[this](wxListEvent&){choose();});insert_->Bind(wxEVT_BUTTON,[this](wxCommandEvent&){choose();});
        load->Bind(wxEVT_BUTTON,[this](wxCommandEvent&){
            wxui::requestOpenFile(this,"Load the selected game's stringtokens.2da","2DA files (*.2da)|*.2da",[this](auto file){
                if(!file)return;
#if defined(__EMSCRIPTEN__)
                neobrowser::BrowserImportLease imported({*file});
#endif
                try {neo2da::TwoDAFile table;table.load(*file);table_=std::move(table);source_->SetLabel(neosettings::pathToWx(*file));populate();}
                catch(const std::exception& e){wxui::showError(this,e);}
            });
        });
        if(context.resources)try {
            const auto source=context.resources("stringtokens",2017);
            if(!source)throw std::runtime_error("stringtokens.2da was not found in this resource context. Load the table explicitly to list named tokens.");
            table_.loadBytes(source->bytes);source_->SetLabel(wxui::toWx(source->sourceDescription));populate();
        }catch(const std::exception& e){source_->SetLabel(wxui::toWx(e.what()));source_->SetToolTip(wxui::toWx(e.what()));}
        wxui::applyTheme(this,wxui::currentDarkMode());
    }
    const std::string& token() const {return token_;}
private:
    void populate() {
        list_->DeleteAllItems();supported_.clear();insert_->Disable();
        if(!table_.loaded()||game_->GetSelection()==0)return;
        try {
            if(table_.columnCount()<7)throw std::runtime_error("stringtokens.2da needs the seven columns read by the game.");
            for(std::size_t i=0;i<table_.rowCount();++i) {
                const auto& raw=table_.sourceCell(i,1);std::size_t used{};const auto type=std::stoi(raw,&used);
                if(used!=raw.size())throw std::runtime_error("Invalid token type in stringtokens.2da row "+table_.rowLabel(i));
                const auto description=tokenDescription(type,game_->GetSelection()==2);
                const auto row=list_->InsertItem(long(i),wxui::toWx("<"+table_.sourceCell(i,0)+">"));
                list_->SetItem(row,1,wxui::toWx(description.empty()?"Unsupported token type for this game: "+std::to_string(type):description));supported_.push_back(!description.empty());
            }
        }catch(const std::exception& e){list_->DeleteAllItems();supported_.clear();source_->SetLabel(wxui::toWx(e.what()));source_->SetToolTip(wxui::toWx(e.what()));}
    }
    void choose() {
        const auto row=list_->GetNextItem(-1,wxLIST_NEXT_ALL,wxLIST_STATE_SELECTED);
        if(row==wxNOT_FOUND||!supported_.at(std::size_t(row)))return;
        token_=wxui::toStd(list_->GetItemText(row));EndModal(wxID_OK);
    }
    neo2da::TwoDAFile table_;std::string token_;
    wxChoice* game_{};wxListCtrl* list_{};wxStaticText* source_{};wxSpinCtrl* number_{};wxButton* insert_{};std::vector<bool> supported_;
};

inline wxString languageLabel(int id,bool kotor) {
    static const std::map<int,const char*> names={{0,"English"},{1,"French"},{2,"German"},{3,"Italian"},{4,"Spanish"},{5,"Polish"},{128,"Korean"},{129,"Traditional Chinese"},{130,"Simplified Chinese"},{131,"Japanese"}};
    const auto name=names.find(id/2);const auto label=name==names.end()?wxString::Format("Language %d",id/2):wxString(name->second);
    if(kotor&&id==0)return label+" (ungendered)";
    if(kotor&&id==1)return label+" (female, ignored by KotOR)";
    return label+(id%2?" (female)":" (male/neutral)");
}

class EditorDialog final : public wxDialog {
public:
    EditorDialog(wxWindow* parent,const wxString& title,const neogff::GffLocalizedStringField& field,Context context)
        :wxDialog(parent,wxID_ANY,title,wxDefaultPosition,parent->FromDIP(wxSize(790,660)),wxDEFAULT_DIALOG_STYLE|wxRESIZE_BORDER),value_(field),context_(std::move(context)) {
        auto* box=new wxBoxSizer(wxVERTICAL);auto* reference=new wxBoxSizer(wxHORIZONTAL);
        reference->Add(new wxStaticText(this,wxID_ANY,"TLK reference (-1 = none)"),0,wxALIGN_CENTER_VERTICAL|wxALL,6);
        reference_=new wxTextCtrl(this,wxID_ANY,field.strref==0xffffffffu?wxString("-1"):wxString::Format("%u",field.strref),wxDefaultPosition,FromDIP(wxSize(130,-1)));reference->Add(reference_,0,wxALL,6);
        auto* load=new wxButton(this,wxID_ANY,"Load TLK...");reference->Add(load,0,wxALL,6);box->Add(reference,0,wxEXPAND);
        language_=new wxChoice(this,wxID_ANY);box->Add(language_,0,wxEXPAND|wxALL,6);
        auto* actions=new wxBoxSizer(wxHORIZONTAL);add_=new wxButton(this,wxID_ANY,"Add override");remove_=new wxButton(this,wxID_ANY,"Use TLK");tokens_=new wxButton(this,wxID_ANY,"Insert token...");
        remove_->SetToolTip("Remove only the selected embedded translation. Other translations and the TLK reference are preserved.");
        for(auto* button:{add_,remove_,tokens_})actions->Add(button,0,wxALL,6);
        box->Add(actions,0,wxEXPAND);
        box->Add(new wxStaticText(this,wxID_ANY,"Embedded override"),0,wxLEFT|wxRIGHT,6);
        text_=new wxTextCtrl(this,wxID_ANY,{},wxDefaultPosition,wxDefaultSize,wxTE_MULTILINE);box->Add(text_,1,wxEXPAND|wxALL,6);
        embeddedStatus_=new wxStaticText(this,wxID_ANY,{});box->Add(embeddedStatus_,0,wxEXPAND|wxALL,6);
        box->Add(new wxStaticText(this,wxID_ANY,"Resolved TLK text (read only)"),0,wxLEFT|wxRIGHT,6);
        resolved_=new wxTextCtrl(this,wxID_ANY,{},wxDefaultPosition,wxDefaultSize,wxTE_MULTILINE|wxTE_READONLY);box->Add(resolved_,1,wxEXPAND|wxALL,6);
        tlkStatus_=new wxStaticText(this,wxID_ANY,{},wxDefaultPosition,wxDefaultSize,wxST_ELLIPSIZE_END|wxST_NO_AUTORESIZE);box->Add(tlkStatus_,0,wxEXPAND|wxALL,6);
        box->Add(CreateButtonSizer(wxOK|wxCANCEL),0,wxALIGN_RIGHT|wxALL,6);SetSizer(box);FindWindow(wxID_OK)->SetLabel("Apply text");
        if(context_.tlk&&context_.tlk->loaded())talk_=context_.tlk;
        else if(!context_.tlkPath.empty())try {ownedTalk_.load(context_.tlkPath);talk_=&ownedTalk_;}catch(const std::exception& e){talkError_=e.what();}
        loadFemale();selected_=talk_?int(talk_->languageId()*2):0;choices();show();
        language_->Bind(wxEVT_CHOICE,[this](wxCommandEvent&){const auto next=ids_.at(language_->GetSelection());try {storeText();selected_=next;show();}catch(const std::exception& e){choices();wxui::showError(this,e);}});
        add_->Bind(wxEVT_BUTTON,[this](wxCommandEvent&){value_.SetStringByID(selected_,"");choices();show();text_->SetFocus();});
        remove_->Bind(wxEVT_BUTTON,[this](wxCommandEvent&){value_.DeleteStringByID(selected_);choices();show();});
        reference_->Bind(wxEVT_TEXT,[this](wxCommandEvent&){resolve();});
        tokens_->Bind(wxEVT_BUTTON,[this](wxCommandEvent&){TokenDialog dialog(this,context_);if(dialog.ShowModal()==wxID_OK) {text_->WriteText(wxui::toWx(dialog.token()));text_->MarkDirty();text_->SetFocus();}});
        load->Bind(wxEVT_BUTTON,[this](wxCommandEvent&){
            wxui::requestOpenFile(this,"Load talk table","TLK files (*.tlk)|*.tlk",[this](auto file){
                if(!file)return;
#if defined(__EMSCRIPTEN__)
                neobrowser::BrowserImportLease imported({*file});
#endif
                try {neotlk::TlkLookup loaded;loaded.load(*file);ownedTalk_=std::move(loaded);talk_=&ownedTalk_;talkError_.clear();loadFemale();resolve();}
                catch(const std::exception& e){wxui::showError(this,e);}
            });
        });
        Bind(wxEVT_BUTTON,[this](wxCommandEvent&){try {storeText();value_.strref=strref();EndModal(wxID_OK);}catch(const std::exception& e){wxui::showError(this,e);}},wxID_OK);
        wxui::applyTheme(this,wxui::currentDarkMode());
    }
    const neogff::GffLocalizedStringField& value() const {return value_;}
private:
    bool kotor() const {return context_.game!=Game::Other;}
    std::uint32_t strref() const {const auto text=wxui::toStd(reference_->GetValue());return text=="-1"?0xffffffffu:neogff::ParseUInt32Decimal(text);}
    void choices() {
        std::map<int,wxString> choices;
        for(const int language:{0,1,2,3,4,5,128,129,130,131})for(int gender=0;gender<2;++gender) {
            const int id=2*language+gender;if(kotor()&&id==1)continue;choices.emplace(id,languageLabel(id,kotor()));
        }
        for(const auto& entry:value_.substrings)choices.emplace(entry.stringid,languageLabel(entry.stringid,kotor()));
        choices.emplace(selected_,languageLabel(selected_,kotor()));language_->Clear();ids_.clear();
        for(const auto& [id,label]:choices) {
            const bool present=std::any_of(value_.substrings.begin(),value_.substrings.end(),[id](const auto& s){return s.stringid==id;});
            language_->Append(label+(present?" [embedded]":" [TLK]"));ids_.push_back(id);if(id==selected_)language_->SetSelection(int(ids_.size()-1));
        }
    }
    void storeText() {
        if(text_->IsModified()) {value_.SetStringByID(selected_,neogff::encodeGffText(wxui::toStd(text_->GetValue()),std::uint32_t(selected_/2)));text_->DiscardEdits();}
    }
    void show() {
        text_->ChangeValue({});text_->DiscardEdits();embeddedStatus_->UnsetToolTip();
        const auto entry=std::find_if(value_.substrings.begin(),value_.substrings.end(),[this](const auto& s){return s.stringid==selected_;});
        const bool present=entry!=value_.substrings.end();add_->Enable(!present);remove_->Enable(present);text_->Enable(present);tokens_->Enable(present&&context_.game!=Game::Other);
        embeddedStatus_->SetLabel(present?"This embedded entry overrides the TLK, including when its text is empty.":"No embedded entry. TLK text is used when a valid reference is available.");
        if(kotor()&&selected_==1)embeddedStatus_->SetLabel("KotOR ignores this English female entry and uses the ungendered English entry or TLK.");
        if(present)try {text_->ChangeValue(wxui::toWx(neogff::decodeGffText(entry->GetString(),std::uint32_t(selected_/2))));}
        catch(const std::exception& e){text_->Disable();tokens_->Disable();embeddedStatus_->SetLabel(wxui::toWx(e.what()));embeddedStatus_->SetToolTip(wxui::toWx(e.what()));}
        resolve();
    }
    void loadFemale() {
        female_.clear();femaleError_.clear();
        if(!talk_||!kotor()||neosettings::pathToWx(talk_->filename().filename()).Lower()!="dialog.tlk")return;
        try {
            const auto path=neoshared::game::findExistingPathCaseInsensitive(talk_->filename().parent_path()/"dialogf.tlk");
            if(std::filesystem::exists(path))female_.load(path);
        }catch(const std::exception& e){femaleError_=e.what();}
    }
    void resolve() {
        resolved_->ChangeValue({});tlkStatus_->UnsetToolTip();
        try {
            const auto ref=strref();if(ref==0xffffffffu) {tlkStatus_->SetLabel("No TLK reference.");return;}
            if(!talkError_.empty())throw std::runtime_error(talkError_);
            if(!talk_)throw std::runtime_error("No talk table loaded. Load the TLK for this language to resolve the reference.");
            const auto language=std::uint32_t(selected_/2);const bool female=selected_%2&&(!kotor()||language!=0);
            if(talk_->languageId()!=language)throw std::runtime_error("The loaded TLK is for a different language. Load the matching talk table.");
            if(female&&!femaleError_.empty())throw std::runtime_error(femaleError_);
            neotlk::TlkResolution value;
            if(kotor())value=neotlk::resolveKotorText({{talk_},female_.loaded()?std::vector<const neotlk::TlkLookup*>{&female_}:std::vector<const neotlk::TlkLookup*>{}},ref,language,female?neotlk::TlkGender::Female:neotlk::TlkGender::Male);
            else value=talk_->resolveEntry(ref);
            if(!value.text)throw std::runtime_error(value.problem());
            resolved_->ChangeValue(wxui::toWx(*value.text));
            auto message="TLK: "+neoshared::pathToUtf8(value.source);
            if(female&&kotor()&&!female_.loaded())message+=" (no female table; the game uses this table)";
            message+=". Tokens are shown as stored.";tlkStatus_->SetLabel(wxui::toWx(message));tlkStatus_->SetToolTip(wxui::toWx(message));
        }catch(const std::exception& e){tlkStatus_->SetLabel(wxui::toWx(e.what()));tlkStatus_->SetToolTip(wxui::toWx(e.what()));}
    }
    neogff::GffLocalizedStringField value_;Context context_;int selected_{};std::vector<int> ids_;
    const neotlk::TlkLookup* talk_{};neotlk::TlkLookup ownedTalk_,female_;std::string talkError_,femaleError_;
    wxTextCtrl *reference_{},*text_{},*resolved_{};wxChoice* language_{};wxButton *add_{},*remove_{},*tokens_{};wxStaticText *embeddedStatus_{},*tlkStatus_{};
};

inline std::unique_ptr<neogff::GffLocalizedStringField> edit(wxWindow* parent,const wxString& title,
        const neogff::GffLocalizedStringField& current,Context context) {
    EditorDialog dialog(parent,title,current,std::move(context));
    if(dialog.ShowModal()!=wxID_OK)return {};
    const auto& value=dialog.value();
    const bool same=value.strref==current.strref&&value.substrings.size()==current.substrings.size()&&
        std::equal(value.substrings.begin(),value.substrings.end(),current.substrings.begin(),[](const auto& a,const auto& b){return a.stringid==b.stringid&&a.GetString()==b.GetString();});
    return same?nullptr:std::make_unique<neogff::GffLocalizedStringField>(value);
}

inline void assign(neogff::GffFile& file,const std::string& path,const neogff::GffLocalizedStringField& value) {
    const auto slash=path.rfind('\\');const auto label=path.substr(slash==std::string::npos?0:slash+1);
    if(!file.GetFieldByLabel(path)) {
        auto& parent=slash==std::string::npos?*file.root():dynamic_cast<neogff::GffStruct&>(*file.GetFieldByLabel(path.substr(0,slash)));
        parent.AddField(std::make_unique<neogff::GffLocalizedStringField>(label,0xffffffffu));
    }
    auto& field=dynamic_cast<neogff::GffLocalizedStringField&>(*file.GetFieldByLabel(path));field=value;field.SetLabel(label);file.dirty(true);
}
inline void assign(neogff::GffModel& model,const std::string& path,const neogff::GffLocalizedStringField& value) {assign(model.gff(),path,value);}
}

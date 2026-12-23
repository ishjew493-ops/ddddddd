#include "stdafx.h"

#include "V8DataModel/ImageLabel.h"
#include "V8DataModel/DataModel.h"
#include "Network/Player.h"
#include "Network/Players.h"
#include <set>
#include <string>
#include <mutex>


namespace RBX {

const char* const sImageLabel = "ImageLabel";


ImageLabel::ImageLabel()
	: DescribedCreatable<ImageLabel,GuiLabel,sImageLabel>("ImageLabel")
	, GuiImageMixin()
{}

IMPLEMENT_GUI_IMAGE_MIXIN(ImageLabel);

static std::set<int>& offlineFriends()
{
	static std::set<int> ids;
	return ids;
}

static std::mutex& offlineMutex()
{
	static std::mutex m;
	return m;
}

void b16SetFriendOfflineImpl(int userId, bool offline)
{
	std::lock_guard<std::mutex> lock(offlineMutex());
	if (offline)
		offlineFriends().insert(userId);
	else
		offlineFriends().erase(userId);
}

static bool isOfflineDot(const ImageLabel* l)
{
	if (l->getName() != "PresenceStatusImage" || !l->getParent())
		return false;
	const int id = atoi(l->getParent()->getName().c_str());
	std::lock_guard<std::mutex> lock(offlineMutex());
	return offlineFriends().count(id) != 0;
}

static void fixPlayerlistIcon(ImageLabel* l)
{
	if (l->getName() == "Background" && strcmp(l->getImage().c_str(), "rbxasset://textures/ui/PlayerList/CharacterBackgroundImage.png") == 0)
	{
		l->setImageTransparency(1.0);
		return;
	}
	if (l->getName() != "MembershipIcon")
		return;
	if (strcmp(l->getImage().c_str(), "rbxasset://textures/ui/Shell/Icons/DefaultProfileIcon.png") != 0)
		return;
	Instance* entry = const_cast<Instance*>(l->getParent());
	if (!entry)
		return;
	Network::Players* players = ServiceProvider::find<Network::Players>(l);
	if (!players)
		return;
	shared_ptr<Instance> child = players->findFirstChildByName2(entry->getName(), false);
	Network::Player* player = child ? Instance::fastDynamicCast<Network::Player>(child.get()) : NULL;
	if (!player || player->getUserID() <= 0)
		return;
	l->setImage(TextureId("http://www.better16.wtf/Thumbs/Avatar.ashx?width=100&height=100&userId=" + std::to_string(player->getUserID())));
}

void ImageLabel::render2d(Adorn* adorn) 
{
	fixPlayerlistIcon(this);
	if (isOfflineDot(this) && getImageColor3().r != 0.55f)
		setImageColor3(Color3(0.55f, 0.55f, 0.55f));
	renderImage(adorn);
}

void ImageLabel::renderBackground2d(Adorn* adorn) 
{
	if(this->getBackgroundTransparency() < 1.0)
	{
		render2dImpl(adorn, getRenderBackgroundColor4());
	}
}

}

void b16SetFriendOffline(int userId, bool offline)
{
	RBX::b16SetFriendOfflineImpl(userId, offline);
}
